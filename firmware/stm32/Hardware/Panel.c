#include <stdio.h>
#include "stm32f10x.h"
#include "MotionUART.h"
#include "Panel.h"

extern float Vertical_Kp, Vertical_Kd;
extern volatile uint32_t mpu_init_status, sonar_echo_us;
static uint8_t oled_address;
static volatile uint32_t ir_frame;
static volatile uint8_t ir_pending, learn_step;
enum { IR_REMOTE, IR_SONAR, IR_SELECT, IR_PLUS, IR_MINUS, IR_STOP, IR_KEY_COUNT };
#define IR_STORE_ADDRESS 0x0800FC00UL
#define IR_STORE_MAGIC 0x49524B32UL
static uint32_t ir_keys[IR_KEY_COUNT];
static uint8_t keys_ready;
static uint8_t save_failed;
static uint8_t select_kd;

static uint32_t KeyChecksum(const uint32_t *keys)
{
    uint32_t checksum = IR_STORE_MAGIC;
    for (uint8_t index = 0; index < IR_KEY_COUNT; ++index)
        checksum = (checksum ^ keys[index]) * 16777619U;
    return checksum;
}

static void LoadKeys(void)
{
    const uint32_t *stored = (const uint32_t *)IR_STORE_ADDRESS;
    if (stored[0] != IR_STORE_MAGIC ||
        stored[IR_KEY_COUNT + 1] != KeyChecksum(stored + 1)) return;
    for (uint8_t index = 0; index < IR_KEY_COUNT; ++index) ir_keys[index] = stored[index + 1];
    keys_ready = 1;
}

static uint8_t SaveKeys(void)
{
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
    FLASH_Status status = FLASH_ErasePage(IR_STORE_ADDRESS);
    for (uint8_t index = 0; status == FLASH_COMPLETE && index < IR_KEY_COUNT; ++index)
        status = FLASH_ProgramWord(IR_STORE_ADDRESS + 4U * (index + 1), ir_keys[index]);
    if (status == FLASH_COMPLETE)
        status = FLASH_ProgramWord(IR_STORE_ADDRESS + 4U * (IR_KEY_COUNT + 1), KeyChecksum(ir_keys));
    if (status == FLASH_COMPLETE) status = FLASH_ProgramWord(IR_STORE_ADDRESS, IR_STORE_MAGIC);
    FLASH_Lock();
    return status == FLASH_COMPLETE;
}

void Panel_Learn(void)
{
    if (!MotionUART_Enabled()) {
        MotionUART_Trip();
        learn_step = 1;
        keys_ready = 0;
        save_failed = 0;
    }
}

void EXTI0_IRQHandler(void)
{
    static uint16_t last_edge;
    static uint8_t bits = 32;
    static uint32_t word;
    EXTI->PR = EXTI_Line0;
    uint16_t now = TIM4->CNT;
    uint16_t gap = now - last_edge;
    last_edge = now;

    if (gap >= 12500 && gap <= 14600) {
        bits = 0;
        word = 0;
    } else if (bits < 32) {
        uint8_t one = gap >= 1800 && gap <= 2600;
        uint8_t zero = gap >= 850 && gap <= 1450;
        if (!one && !zero) {
            bits = 32;
            return;
        }
        if (one) word |= 1UL << bits;
        if (++bits == 32 && ((word >> 16) ^ (word >> 24)) % 256 == 255) {
            ir_frame = word;
            ir_pending = 1;
        }
    }
}

static void ApplyIR(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    uint8_t pending = ir_pending;
    uint32_t frame = ir_frame;
    ir_pending = 0;
    if (pending) {
        if (learn_step && !MotionUART_Enabled()) {
            uint8_t duplicate = 0;
            for (uint8_t index = 0; index + 1 < learn_step; ++index)
                if (ir_keys[index] == frame) duplicate = 1;
            if (!duplicate) {
                ir_keys[learn_step - 1] = frame;
                if (++learn_step > IR_KEY_COUNT) {
                    learn_step = 0;
                    keys_ready = 1;
                    save_failed = !SaveKeys();
                }
            }
        } else if (!keys_ready && !MotionUART_Enabled()) {
            Panel_Learn();
        } else if (keys_ready && frame == ir_keys[IR_STOP]) {
            MotionUART_Trip();
        } else if (keys_ready && frame == ir_keys[IR_REMOTE]) {
            MotionUART_SelectMode(MOTION_REMOTE);
        } else if (keys_ready && frame == ir_keys[IR_SONAR]) {
#ifdef MOTION_BLUETOOTH
            MotionUART_SelectMode(MOTION_BLUETOOTH_REMOTE);
#else
            MotionUART_SelectMode(MOTION_SONAR);
#endif
        } else if (keys_ready && !MotionUART_Enabled()) {
            if (frame == ir_keys[IR_SELECT]) select_kd ^= 1;
            int increment = 0;
            if (frame == ir_keys[IR_PLUS]) increment = 1;
            if (frame == ir_keys[IR_MINUS]) increment = -1;
            if (increment && select_kd) {
                float value = Vertical_Kd + 0.05f * increment;
                if (value >= 1.0f && value <= 2.6f) Vertical_Kd = value;
            } else if (increment) {
                float value = Vertical_Kp + 5.0f * increment;
                if (value >= 440.0f && value <= 640.0f) Vertical_Kp = value;
            }
        }
    }
    __set_PRIMASK(mask);
}

#define OLED_SCL GPIO_Pin_8
#define OLED_SDA GPIO_Pin_9

static void OLED_Delay(void)
{
    uint16_t start = TIM4->CNT;
    while ((uint16_t)(TIM4->CNT - start) < 5U) { }
}

static uint8_t OLED_ClockHigh(void)
{
    GPIOB->BSRR = OLED_SCL;
    uint16_t start = TIM4->CNT;
    while (!(GPIOB->IDR & OLED_SCL)) {
        if ((uint16_t)(TIM4->CNT - start) >= 500U) return 0;
    }
    OLED_Delay();
    return 1;
}

static void OLED_Stop(void)
{
    GPIOB->BRR = OLED_SCL | OLED_SDA;
    OLED_Delay();
    (void)OLED_ClockHigh();
    GPIOB->BSRR = OLED_SDA;
    OLED_Delay();
}

static void OLED_BusInit(void)
{
    GPIO_InitTypeDef gpio;
    GPIOB->BSRR = OLED_SCL | OLED_SDA;
    gpio.GPIO_Pin = OLED_SCL | OLED_SDA;
    gpio.GPIO_Mode = GPIO_Mode_Out_OD;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOB, &gpio);
    if (!(GPIOB->IDR & OLED_SDA)) {
        for (uint8_t pulse = 0; pulse < 9 && !(GPIOB->IDR & OLED_SDA); ++pulse) {
            GPIOB->BRR = OLED_SCL;
            OLED_Delay();
            if (!OLED_ClockHigh()) break;
        }
        OLED_Stop();
    }
}

static uint8_t OLED_SendByte(uint8_t value)
{
    for (uint8_t bit = 0x80; bit; bit >>= 1) {
        if (value & bit) GPIOB->BSRR = OLED_SDA;
        else GPIOB->BRR = OLED_SDA;
        OLED_Delay();
        if (!OLED_ClockHigh()) return 0;
        GPIOB->BRR = OLED_SCL;
    }
    GPIOB->BSRR = OLED_SDA;
    OLED_Delay();
    uint8_t ack = OLED_ClockHigh() && !(GPIOB->IDR & OLED_SDA);
    GPIOB->BRR = OLED_SCL;
    return ack;
}

static uint8_t OLED_Write(uint8_t control, const uint8_t *buffer, uint8_t length)
{
    GPIOB->BSRR = OLED_SDA;
    if (!OLED_ClockHigh() || !(GPIOB->IDR & OLED_SDA)) return 0;
    GPIOB->BRR = OLED_SDA;
    OLED_Delay();
    GPIOB->BRR = OLED_SCL;
    uint8_t ok = OLED_SendByte(oled_address << 1) && OLED_SendByte(control);
    while (ok && length--) ok = OLED_SendByte(*buffer++);
    OLED_Stop();
    return ok;
}

static uint8_t OLED_Page(uint8_t row, uint8_t column, const uint8_t *data, uint8_t length)
{
    uint8_t commands[] = {0xB0 | row, column & 0x0F, 0x10 | (column >> 4)};
    return OLED_Write(0, commands, sizeof(commands)) &&
           OLED_Write(0x40, data, length);
}

static uint8_t OLED_Start(void)
{
    static const uint8_t init[] = {
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0, 0x40,
        0x8D, 0x14, /* SSD1306 charge pump */
        0xAD, 0x8B, /* SH1106 DC-DC */
        0x20, 0x02, /* SSD1306 page mode */
        0xA1, 0xC8, 0xDA, 0x12, 0x81, 0x7F, 0xD9, 0xF1, 0xDB, 0x20, 0xA4, 0xA6
    };
    static const uint8_t blank[132];
    static const uint8_t display_on = 0xAF;
    if (!OLED_Write(0, init, sizeof(init))) return 0;
    for (uint8_t page = 0; page < 8; ++page) {
        if (!OLED_Page(page, 0, blank, sizeof(blank))) break;
    }
    return OLED_Write(0, &display_on, 1);
}

static uint8_t OLED_Row(uint8_t row, const char *message)
{
    static const uint8_t digits[][5] = {
        {0x3e,0x51,0x49,0x45,0x3e}, {0,0x42,0x7f,0x40,0},
        {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4b,0x31},
        {0x18,0x14,0x12,0x7f,0x10}, {0x27,0x45,0x45,0x45,0x39},
        {0x3c,0x4a,0x49,0x49,0x30}, {1,0x71,9,5,3},
        {0x36,0x49,0x49,0x49,0x36}, {6,0x49,0x49,0x29,0x1e}
    };
    static const uint8_t letters[][5] = {
        {0x7f,9,9,9,6}, {0x7f,0x41,0x41,0x22,0x1c}, {0x7f,0x49,0x49,0x49,0x41},
        {0,0x41,0x7f,0x41,0}, {0x7f,9,0x19,0x29,0x46},
        {0x7f,2,0x0c,2,0x7f}
    };
    static const char labels[] = "PDEIRM";
    uint8_t data[128] = {0};
    for (uint8_t pos = 0; pos < 21 && message[pos]; ++pos) {
        char letter = message[pos];
        for (uint8_t col = 0; col < 5; ++col) {
            uint8_t pixels = 0;
            if (letter >= '0' && letter <= '9') pixels = digits[letter - '0'][col];
            for (uint8_t k = 0; labels[k]; ++k)
                if (letter == labels[k]) pixels = letters[k][col];
            if (letter == '-') pixels = 8;
            if (letter == '.' && col == 2) pixels = 0x40;
            data[pos * 6 + col] = pixels;
        }
    }
    /* 128 visible columns of the SH1106 start at RAM column 2.
       The SSD1306 shows a two-column left margin using the same rows. */
    return OLED_Page(row, 2, data, sizeof(data));
}

void Panel_Init(void)
{
    GPIO_InitTypeDef gpio;
    NVIC_InitTypeDef irq;
    LoadKeys();
    OLED_BusInit();
    gpio.GPIO_Pin = GPIO_Pin_0;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOA, &gpio);
    GPIO_EXTILineConfig(GPIO_PortSourceGPIOA, GPIO_PinSource0);
    EXTI->FTSR |= EXTI_Line0;
    EXTI->PR = EXTI_Line0;
    EXTI->IMR |= EXTI_Line0;
    irq.NVIC_IRQChannel = EXTI0_IRQn;
    irq.NVIC_IRQChannelPreemptionPriority = 1;
    irq.NVIC_IRQChannelSubPriority = 1;
    irq.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&irq);
}

void Panel_Poll(void)
{
    static uint32_t next_refresh;
    static uint8_t ready, row;
    ApplyIR();
    uint32_t now = MotionUART_Millis();
    if ((int32_t)(now - next_refresh) < 0) return;

    if (!ready) {
        next_refresh = now + 1000;
        OLED_BusInit();
        oled_address = 0x3C;
        if (!OLED_Start()) {
            oled_address = 0x3D;
            if (!OLED_Start()) return;
        }
        ready = 1;
        row = 0;
    }
    next_refresh = now + 80;
    char line[20];
    switch (row) {
    case 0: snprintf(line, sizeof(line), "P %ld", (long)Vertical_Kp); break;
    case 1: {
        unsigned kd = (unsigned)(Vertical_Kd * 100 + 0.5f);
        snprintf(line, sizeof(line), "D %u.%02u", kd / 100, kd % 100);
        break;
    }
    case 2: snprintf(line, sizeof(line), "E %lu", (unsigned long)mpu_init_status); break;
    case 3:
        if (sonar_echo_us >= 100 && sonar_echo_us <= 25000)
            snprintf(line, sizeof(line), "R %lu", (unsigned long)((sonar_echo_us * 343U + 1000) / 2000U));
        else snprintf(line, sizeof(line), "R -");
        break;
    case 4:
        if (save_failed) snprintf(line, sizeof(line), "IR E");
        else snprintf(line, sizeof(line), "IR %u", learn_step);
        break;
    case 5: snprintf(line, sizeof(line), "M %u", (unsigned)MotionUART_GetMode()); break;
    default: line[0] = 0; break;
    }
    if (!OLED_Row(row, line)) ready = 0;
    row = (row + 1) & 7;
}
