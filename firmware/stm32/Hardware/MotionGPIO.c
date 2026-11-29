#include "MotionGPIO.h"
#include "Motor.h"

static volatile uint16_t heartbeat_age = MOTION_TIMEOUT_MS;
static volatile uint16_t imu_age = IMU_TIMEOUT_MS;
static volatile uint8_t fault = 1;
static uint8_t last_heartbeat;
static uint8_t heartbeat_seen;
static uint8_t released;

void MotionGPIO_Trip(void)
{
    fault = 1;
    released = 0;
    Load(0, 0);
}

uint8_t MotionGPIO_Enabled(void)
{
    return !fault && heartbeat_age < MOTION_TIMEOUT_MS &&
           imu_age < IMU_TIMEOUT_MS &&
           ((GPIOA->IDR & MOTION_ENABLE) != 0);
}

void MotionGPIO_IMUHealthy(void)
{
    imu_age = 0;
}

void MotionGPIO_Read(float *speed, float *turn)
{
    uint16_t pins = GPIOA->IDR;
    *speed = 0;
    *turn = 0;
    if (!MotionGPIO_Enabled()) return;
    /* Conflicting directions cancel only their own axis. */
    if ((pins & (MOTION_FORWARD | MOTION_REVERSE)) == MOTION_FORWARD) *speed = 18;
    if ((pins & (MOTION_FORWARD | MOTION_REVERSE)) == MOTION_REVERSE) *speed = -18;
    if ((pins & (MOTION_LEFT | MOTION_RIGHT)) == MOTION_LEFT) *turn = -70;
    if ((pins & (MOTION_LEFT | MOTION_RIGHT)) == MOTION_RIGHT) *turn = 70;
}

void MotionGPIO_Init(void)
{
    GPIO_InitTypeDef gpio;
    TIM_TimeBaseInitTypeDef timer;
    NVIC_InitTypeDef irq;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    gpio.GPIO_Pin = MOTION_ENABLE | MOTION_FORWARD | MOTION_REVERSE |
                    MOTION_LEFT | MOTION_RIGHT | MOTION_HEARTBEAT;
    gpio.GPIO_Mode = GPIO_Mode_IPD;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOA, &gpio);
    last_heartbeat = (GPIOA->IDR & MOTION_HEARTBEAT) != 0;
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);
    TIM_TimeBaseStructInit(&timer);
    timer.TIM_Prescaler = 7200 - 1;
    timer.TIM_Period = 10 - 1; /* 1 ms with 72 MHz TIM2 clock. */
    TIM_TimeBaseInit(TIM2, &timer);
    TIM_ClearITPendingBit(TIM2, TIM_IT_Update);
    TIM_ITConfig(TIM2, TIM_IT_Update, ENABLE);
    irq.NVIC_IRQChannel = TIM2_IRQn;
    irq.NVIC_IRQChannelPreemptionPriority = 0;
    irq.NVIC_IRQChannelSubPriority = 0;
    irq.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&irq);
    TIM_Cmd(TIM2, ENABLE);
}

void TIM2_IRQHandler(void)
{
    uint16_t pins;
    uint8_t heartbeat;
    if (TIM_GetITStatus(TIM2, TIM_IT_Update) == RESET) return;
    TIM_ClearITPendingBit(TIM2, TIM_IT_Update);
    pins = GPIOA->IDR;
    heartbeat = (pins & MOTION_HEARTBEAT) != 0;
    if (heartbeat_age < MOTION_TIMEOUT_MS) ++heartbeat_age;
    if (imu_age < IMU_TIMEOUT_MS) ++imu_age;
    if (heartbeat != last_heartbeat) {
        heartbeat_age = 0;
        heartbeat_seen = 1;
        last_heartbeat = heartbeat;
    }
    if (!(pins & MOTION_ENABLE)) {
        fault = 1;
        released = 1;
        Load(0, 0);
    } else if (heartbeat_age >= MOTION_TIMEOUT_MS || imu_age >= IMU_TIMEOUT_MS) {
        MotionGPIO_Trip();
    } else if (released && heartbeat_seen) {
        fault = 0;
        released = 0;
    }
}