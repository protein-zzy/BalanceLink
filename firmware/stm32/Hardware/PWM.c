#include "stm32f10x.h"
#include "PWM.h"

static volatile uint16_t duty_a;

void PWM_SetA(uint16_t duty)
{
    duty_a = duty;
    if (!duty) GPIOB->BRR = GPIO_Pin_12;
}

void TIM1_UP_IRQHandler(void)
{
    TIM_ClearITPendingBit(TIM1, TIM_IT_Update);
    uint16_t duty = duty_a;
    TIM1->DIER &= ~TIM_DIER_CC1IE;
    TIM1->CCR1 = duty;
    TIM_ClearITPendingBit(TIM1, TIM_IT_CC1);
    GPIOB->BRR = GPIO_Pin_12;
    if (duty > TIM1->CNT && (GPIOB->ODR & GPIO_Pin_15)) {
        GPIOB->BSRR = GPIO_Pin_12;
        TIM1->DIER |= TIM_DIER_CC1IE;
    }
}

void TIM1_CC_IRQHandler(void)
{
    if (!TIM_GetITStatus(TIM1, TIM_IT_CC1)) return;
    GPIOB->BRR = GPIO_Pin_12;
    TIM_ClearITPendingBit(TIM1, TIM_IT_CC1);
    TIM1->DIER &= ~TIM_DIER_CC1IE;
}

void PWM_Init(void)
{
    GPIO_InitTypeDef gpio;
    TIM_TimeBaseInitTypeDef timer;
    TIM_OCInitTypeDef output;
    NVIC_InitTypeDef irq;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_TIM1, ENABLE);
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Pin = GPIO_Pin_10;
    GPIO_Init(GPIOA, &gpio);

    TIM_TimeBaseStructInit(&timer);
    timer.TIM_Period = 7199;
    TIM_TimeBaseInit(TIM1, &timer);
    TIM_OCStructInit(&output);
    TIM_OC1Init(TIM1, &output);
    output.TIM_OCMode = TIM_OCMode_PWM1;
    output.TIM_OutputState = TIM_OutputState_Enable;
    TIM_OC3Init(TIM1, &output);
    TIM_OC3PreloadConfig(TIM1, TIM_OCPreload_Enable);
    TIM_GenerateEvent(TIM1, TIM_EventSource_Update);
    TIM_ClearITPendingBit(TIM1, TIM_IT_Update | TIM_IT_CC1);
    TIM_ITConfig(TIM1, TIM_IT_Update, ENABLE);
    irq.NVIC_IRQChannelPreemptionPriority = 1;
    irq.NVIC_IRQChannelSubPriority = 0;
    irq.NVIC_IRQChannelCmd = ENABLE;
    irq.NVIC_IRQChannel = TIM1_UP_IRQn;
    NVIC_Init(&irq);
    irq.NVIC_IRQChannel = TIM1_CC_IRQn;
    NVIC_Init(&irq);
    TIM_CtrlPWMOutputs(TIM1, ENABLE);
    TIM_Cmd(TIM1, ENABLE);
}
