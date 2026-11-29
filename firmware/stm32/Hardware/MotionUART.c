#include <string.h>
#include "MotionUART.h"
#include "Motor.h"
#include "Panel.h"

#define COMMAND_TIMEOUT_MS 300U
#define IMU_TIMEOUT_MS 50U
#define STARTUP_UPRIGHT_MS 2000U

#define SONAR_NEAR_MM 200
#define SONAR_FRESH_MS 150U

volatile uint32_t firmware_millis;
static volatile MotionMode motion_mode;
static volatile uint16_t command_age = COMMAND_TIMEOUT_MS;
static volatile uint16_t imu_age = IMU_TIMEOUT_MS;
static volatile uint8_t startup_pending = 1;
static volatile uint16_t upright_ms;
static volatile uint8_t arm_ready;
static volatile uint8_t upright;
static volatile uint8_t command_received;
static volatile int32_t sonar_distance = -1;
static volatile uint32_t sonar_timestamp;
static volatile int8_t speed_target, turn_target;
static volatile char ai_reply;

static uint8_t DistanceClear(void)
{
    return sonar_distance >= SONAR_NEAR_MM &&
           firmware_millis - sonar_timestamp < SONAR_FRESH_MS;
}

void MotionUART_Trip(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    Motor_Disable();
    motion_mode = MOTION_DISABLED;
    startup_pending = 0;
    arm_ready = 0;
    speed_target = 0;
    turn_target = 0;
    __set_PRIMASK(mask);
}

uint8_t MotionUART_Enabled(void)
{
    return imu_age < IMU_TIMEOUT_MS &&
           motion_mode != MOTION_DISABLED &&
           ((motion_mode != MOTION_REMOTE && motion_mode != MOTION_BLUETOOTH_REMOTE) ||
            !command_received ||
            command_age < COMMAND_TIMEOUT_MS);
}

MotionMode MotionUART_GetMode(void)
{
    return motion_mode;
}

void MotionUART_SelectMode(MotionMode mode)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (imu_age < IMU_TIMEOUT_MS && (MotionUART_Enabled() || upright)) {
        startup_pending = 0;
        arm_ready = 0;
        speed_target = 0;
        turn_target = 0;
        command_received = 0;
        command_age = 0;
        motion_mode = mode;
    }
    __set_PRIMASK(mask);
}

void MotionUART_IMUHealthy(uint8_t can_arm)
{
    upright = can_arm;
    imu_age = 0;
}

void MotionUART_IMUInvalid(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    upright = 0;
    imu_age = IMU_TIMEOUT_MS;
    upright_ms = 0;
    if (motion_mode != MOTION_DISABLED) MotionUART_Trip();
    __set_PRIMASK(mask);
}

void MotionUART_Read(float *speed, float *turn)
{
    MotionMode mode = motion_mode;
    *speed = 0;
    *turn = 0;
    if (mode == MOTION_REMOTE || mode == MOTION_BLUETOOTH_REMOTE) {
        *speed = speed_target;
        *turn = turn_target;
        /* Hold both translation directions until the sonar orientation is verified. */
        if (*speed && !DistanceClear()) {
            *speed = 0;
        }
    } else if (mode == MOTION_SONAR && sonar_distance > 0 && sonar_distance < SONAR_NEAR_MM &&
               firmware_millis - sonar_timestamp < SONAR_FRESH_MS) {
        *speed = -18;
    }
}

uint32_t MotionUART_Millis(void)
{
    return firmware_millis;
}

static void ApplyMovement(char command, MotionMode source_mode)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (motion_mode == source_mode && MotionUART_Enabled()) {
        speed_target = command == 'F' ? 18 : command == 'B' ? -18 : 0;
        turn_target = command == 'L' ? -70 : command == 'R' ? 70 : 0;
        command_age = 0;
        command_received = 1;
    }
    __set_PRIMASK(mask);
}

static void ApplyCommand(const char *command)
{
    /* Existing clients may still send the sonar start command. */
    if (strcmp(command, "SONAR") == 0) return;
    if (strcmp(command, "IRLEARN") == 0) {
        Panel_Learn();
        return;
    }

    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    if (command[0] == 'A' && command[1] == 'I' && command[2] && !command[3]) {
        char action = command[2];
        if (action == 'P') {
            ai_reply = '?';
        } else if (motion_mode == MOTION_REMOTE && MotionUART_Enabled() &&
                   strchr("NFBLR", action)) {
            if ((action == 'F' || action == 'B') && !DistanceClear()) {
                ApplyMovement('N', MOTION_REMOTE);
                ai_reply = '!';
            } else {
                ApplyMovement(action, MOTION_REMOTE);
                ai_reply = '@';
            }
        } else {
            ai_reply = '!';
        }
    } else if (strcmp(command, "STOP") == 0) {
        MotionUART_Trip();
        arm_ready = 1;
        command_age = 0;
    } else if (strcmp(command, "ARM") == 0) {
        if (arm_ready && command_age < COMMAND_TIMEOUT_MS && imu_age < IMU_TIMEOUT_MS && upright) {
            MotionUART_SelectMode(MOTION_REMOTE);
        }
    } else if (command[0] && !command[1] && strchr("NFBLR", command[0])) {
        ApplyMovement(command[0], MOTION_REMOTE);
    } else if (motion_mode == MOTION_REMOTE) {
        if (motion_mode == MOTION_REMOTE) MotionUART_Trip();
    }
    __set_PRIMASK(mask);
}

void USART2_IRQHandler(void)
{
    static char line[8];
    static uint8_t length, discard;
    uint16_t status = USART2->SR;
    if (!(status & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE))) return;

    char byte = (char)USART2->DR;
    if (status & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) {
        length = 0;
        discard = 1;
        if (motion_mode != MOTION_BLUETOOTH_REMOTE) MotionUART_Trip();
    } else if (byte == '\r' || byte == '\n') {
        if (!discard && length) {
            line[length] = '\0';
            ApplyCommand(line);
        }
        discard = length = 0;
    } else if (!discard) {
        if (length == sizeof(line) - 1 || byte < 'A' || byte > 'Z') {
            discard = 1;
            if (motion_mode == MOTION_REMOTE) MotionUART_Trip();
        } else {
            line[length++] = byte;
        }
    }
}

#ifdef MOTION_BLUETOOTH
void USART1_IRQHandler(void)
{
    const uint16_t errors = USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE;
    uint16_t status = USART1->SR;
    if (!(status & (USART_SR_RXNE | errors))) return;
    uint8_t byte = (uint8_t)USART1->DR;
    if (status & errors) {
        if (motion_mode == MOTION_BLUETOOTH_REMOTE)
            MotionUART_Trip();
        return;
    }
    static const char commands[] = "FBLRN";
    if (byte >= 'A' && byte <= 'E')
        ApplyMovement(commands[byte - 'A'], MOTION_BLUETOOTH_REMOTE);
}

static void Bluetooth_Init(void)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef serial;
    NVIC_InitTypeDef irq;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO | RCC_APB2Periph_GPIOB |
                          RCC_APB2Periph_USART1, ENABLE);
    /* Keep SWD available while PA15/PB3 remain assigned to the encoder. */
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_CFG) |
                 AFIO_MAPR_SWJ_CFG_JTAGDISABLE | AFIO_MAPR_USART1_REMAP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Pin = GPIO_Pin_6;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOB, &gpio);
    gpio.GPIO_Pin = GPIO_Pin_7;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOB, &gpio);
    USART_StructInit(&serial);
    serial.USART_BaudRate = 9600;
    USART_Init(USART1, &serial);
    irq.NVIC_IRQChannel = USART1_IRQn;
    irq.NVIC_IRQChannelPreemptionPriority = 1;
    irq.NVIC_IRQChannelSubPriority = 0;
    irq.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&irq);
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
    USART_Cmd(USART1, ENABLE);
}
#endif

void TIM4_IRQHandler(void)
{
    if (TIM_GetITStatus(TIM4, TIM_IT_CC1) == RESET) return;
    TIM_ClearITPendingBit(TIM4, TIM_IT_CC1);
    TIM4->CCR1 += 1000;
    ++firmware_millis;
    if (command_age < COMMAND_TIMEOUT_MS) ++command_age;
    if (imu_age < IMU_TIMEOUT_MS) ++imu_age;
    if (motion_mode != MOTION_DISABLED && !MotionUART_Enabled()) {
        MotionUART_Trip();
    }
    if (startup_pending) {
        if (!upright || imu_age >= IMU_TIMEOUT_MS) {
            upright_ms = 0;
        } else if (++upright_ms >= STARTUP_UPRIGHT_MS) {
            startup_pending = 0;
            motion_mode = MOTION_STANDALONE;
        }
    }
}

static void SendChar(char byte)
{
    while (!(USART2->SR & USART_SR_TXE)) { }
    USART2->DR = (uint8_t)byte;
}

void MotionUART_Poll(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    char reply = ai_reply;
    ai_reply = 0;
    __set_PRIMASK(mask);
    if (reply) SendChar(reply);
}

void MotionUART_ReportDistance(int32_t millimeters)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    sonar_distance = millimeters;
    sonar_timestamp = firmware_millis;
    __set_PRIMASK(mask);
    char digits[10];
    unsigned count = 0;
    SendChar('D');
    SendChar('=');
    if (millimeters < 0) {
        SendChar('-');
        millimeters = -millimeters;
    }
    do {
        digits[count++] = '0' + millimeters % 10;
        millimeters /= 10;
    } while (millimeters);
    while (count) SendChar(digits[--count]);
    SendChar('\n');
}

void MotionUART_Init(void)
{
    GPIO_InitTypeDef gpio;
    TIM_TimeBaseInitTypeDef timer;
    RCC_ClocksTypeDef clocks;
    USART_InitTypeDef serial;
    NVIC_InitTypeDef irq;

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM4 | RCC_APB1Periph_USART2, ENABLE);
    RCC_GetClocksFreq(&clocks);
    uint32_t timer_clock = clocks.PCLK1_Frequency;
    if (clocks.PCLK1_Frequency != clocks.HCLK_Frequency) timer_clock *= 2;
    TIM_TimeBaseStructInit(&timer);
    timer.TIM_Prescaler = timer_clock / 1000000 - 1;
    TIM_TimeBaseInit(TIM4, &timer);
    TIM_SetCompare1(TIM4, 1000);
    TIM_ClearITPendingBit(TIM4, TIM_IT_CC1);
    TIM_ITConfig(TIM4, TIM_IT_CC1, ENABLE);

    irq.NVIC_IRQChannel = TIM4_IRQn;
    irq.NVIC_IRQChannelPreemptionPriority = 0;
    irq.NVIC_IRQChannelSubPriority = 0;
    irq.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&irq);
    TIM_Cmd(TIM4, ENABLE);

    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Pin = GPIO_Pin_2;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &gpio);
    gpio.GPIO_Pin = GPIO_Pin_3;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &gpio);

    USART_StructInit(&serial);
    serial.USART_BaudRate = 115200;
    USART_Init(USART2, &serial);
    irq.NVIC_IRQChannel = USART2_IRQn;
    irq.NVIC_IRQChannelPreemptionPriority = 1;
    NVIC_Init(&irq);
    USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);
    USART_Cmd(USART2, ENABLE);
#ifdef MOTION_BLUETOOTH
    Bluetooth_Init();
#endif
}
