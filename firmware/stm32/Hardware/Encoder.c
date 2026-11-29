#include "stm32f10x.h"
#include "Encoder.h"

static volatile uint16_t e1_count;
static uint8_t e1_state;

void EXTI15_10_IRQHandler(void)
{
    static const int8_t transitions[16] = {
        0, 1,-1, 0, -1, 0, 0, 1, 1, 0, 0,-1, 0,-1, 1, 0
    };
    EXTI->PR = EXTI_Line11 | EXTI_Line12;
    uint8_t state = (GPIOA->IDR >> 11) & 3;
    e1_count += transitions[(e1_state << 2) | state];
    e1_state = state;
}

void Encoder_Init(void)
{
    GPIO_InitTypeDef gpio;
    TIM_ICInitTypeDef input;
    NVIC_InitTypeDef irq;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB |
                          RCC_APB2Periph_AFIO, ENABLE);
    AFIO->MAPR = (AFIO->MAPR & ~(AFIO_MAPR_TIM2_REMAP | AFIO_MAPR_SWJ_CFG)) |
                 AFIO_MAPR_TIM2_REMAP_PARTIALREMAP1 | AFIO_MAPR_SWJ_CFG_JTAGDISABLE;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    gpio.GPIO_Pin = GPIO_Pin_11 | GPIO_Pin_12 | GPIO_Pin_15;
    GPIO_Init(GPIOA, &gpio);
    gpio.GPIO_Pin = GPIO_Pin_3;
    GPIO_Init(GPIOB, &gpio);
    e1_state = (GPIOA->IDR >> 11) & 3;
    GPIO_EXTILineConfig(GPIO_PortSourceGPIOA, GPIO_PinSource11);
    GPIO_EXTILineConfig(GPIO_PortSourceGPIOA, GPIO_PinSource12);
    EXTI->RTSR |= EXTI_Line11 | EXTI_Line12;
    EXTI->FTSR |= EXTI_Line11 | EXTI_Line12;
    EXTI->PR = EXTI_Line11 | EXTI_Line12;
    EXTI->IMR |= EXTI_Line11 | EXTI_Line12;
    irq.NVIC_IRQChannel = EXTI15_10_IRQn;
    irq.NVIC_IRQChannelPreemptionPriority = 1;
    irq.NVIC_IRQChannelSubPriority = 0;
    irq.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&irq);

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);
    TIM_EncoderInterfaceConfig(TIM2, TIM_EncoderMode_TI12,
                               TIM_ICPolarity_Rising, TIM_ICPolarity_Rising);
    TIM_ICStructInit(&input);
    input.TIM_ICFilter = 10;
    TIM_ICInit(TIM2, &input);
    input.TIM_Channel = TIM_Channel_2;
    TIM_ICInit(TIM2, &input);
    TIM_SetCounter(TIM2, 0);
    TIM_Cmd(TIM2, ENABLE);
}

int Read_Speed(int timer)
{
    static uint16_t previous_hardware, previous_software;
    uint16_t *previous = timer == 2 ? &previous_hardware : &previous_software;
    uint16_t current = timer == 2 ? TIM_GetCounter(TIM2) : e1_count;
    int16_t counts = (int16_t)(current - *previous);
    *previous = current;
    return counts;
}
