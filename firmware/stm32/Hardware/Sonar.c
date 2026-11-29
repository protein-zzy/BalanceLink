#include "stm32f10x.h"
#include "MotionUART.h"
#include "Sonar.h"

typedef enum { SONAR_IDLE, SONAR_WAIT_RISE, SONAR_WAIT_FALL, SONAR_COMPLETE } EchoState;
static volatile EchoState echo_state;
static uint32_t trigger_ms;
static uint16_t echo_start;
volatile uint32_t sonar_echo_us;

void Sonar_Init(void)
{
    GPIO_InitTypeDef gpio;
    EXTI_InitTypeDef exti;
    NVIC_InitTypeDef irq;

    GPIO_ResetBits(GPIOA, GPIO_Pin_4);
    gpio.GPIO_Pin = GPIO_Pin_4;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_5;
    gpio.GPIO_Mode = GPIO_Mode_IPD;
    GPIO_Init(GPIOA, &gpio);
    GPIO_EXTILineConfig(GPIO_PortSourceGPIOA, GPIO_PinSource5);
    EXTI_ClearITPendingBit(EXTI_Line5);
    exti.EXTI_Line = EXTI_Line5;
    exti.EXTI_Mode = EXTI_Mode_Interrupt;
    exti.EXTI_Trigger = EXTI_Trigger_Rising_Falling;
    exti.EXTI_LineCmd = ENABLE;
    EXTI_Init(&exti);

    irq.NVIC_IRQChannel = EXTI9_5_IRQn;
    irq.NVIC_IRQChannelPreemptionPriority = 1;
    irq.NVIC_IRQChannelSubPriority = 1;
    irq.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&irq);
}

void EXTI9_5_IRQHandler(void)
{
    if (!EXTI_GetITStatus(EXTI_Line5)) return;
    uint16_t timestamp = TIM_GetCounter(TIM4);
    EXTI_ClearITPendingBit(EXTI_Line5);
    if (echo_state == SONAR_WAIT_RISE && GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_5)) {
        echo_start = timestamp;
        echo_state = SONAR_WAIT_FALL;
    } else if (echo_state == SONAR_WAIT_FALL && !GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_5)) {
        sonar_echo_us = (uint16_t)(timestamp - echo_start);
        echo_state = SONAR_COMPLETE;
    }
}

void Sonar_Poll(void)
{
    uint32_t now = MotionUART_Millis();
    uint32_t age = now - trigger_ms;
    if (echo_state == SONAR_COMPLETE) {
        echo_state = SONAR_IDLE;
        int32_t mm = (sonar_echo_us >= 100 && sonar_echo_us <= 25000) ?
                     (int32_t)((sonar_echo_us * 343U + 1000U) / 2000U) : -1;
        MotionUART_ReportDistance(mm);
    } else if (echo_state != SONAR_IDLE && age >= 30) {
        uint32_t mask = __get_PRIMASK();
        __disable_irq();
        if (echo_state != SONAR_COMPLETE) {
            echo_state = SONAR_IDLE;
            sonar_echo_us = 0;
        }
        __set_PRIMASK(mask);
        if (echo_state == SONAR_IDLE) MotionUART_ReportDistance(-1);
    }

    if (echo_state == SONAR_IDLE && age >= 60) {
        uint32_t mask = __get_PRIMASK();
        __disable_irq();
        EXTI_ClearITPendingBit(EXTI_Line5);
        trigger_ms = now;
        echo_state = SONAR_WAIT_RISE;
        GPIO_SetBits(GPIOA, GPIO_Pin_4);
        uint16_t start = TIM_GetCounter(TIM4);
        while ((uint16_t)(TIM_GetCounter(TIM4) - start) < 12) { }
        GPIO_ResetBits(GPIOA, GPIO_Pin_4);
        __set_PRIMASK(mask);
    }
}
