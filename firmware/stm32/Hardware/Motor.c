#include "Motor.h"
#include "PWM.h"

#define STBY GPIO_Pin_15
#define BIN1 GPIO_Pin_8
#define BIN2 GPIO_Pin_9
#define AIN2 GPIO_Pin_13
#define AIN1 GPIO_Pin_14

extern int PWM_MAX, PWM_MIN;

void Motor_Init(void)
{
    GPIO_InitTypeDef gpio;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Pin = STBY | AIN1 | AIN2 | GPIO_Pin_12;
    GPIO_ResetBits(GPIOB, gpio.GPIO_Pin);
    GPIO_Init(GPIOB, &gpio);
    gpio.GPIO_Pin = BIN1 | BIN2;
    GPIO_ResetBits(GPIOA, gpio.GPIO_Pin);
    GPIO_Init(GPIOA, &gpio);
    PWM_Init();
}

void Motor_Disable(void)
{
    GPIO_ResetBits(GPIOB, STBY);
    PWM_SetA(0);
    TIM_SetCompare3(TIM1, 0);
}

void Motor_Enable(void)
{
    GPIO_SetBits(GPIOB, STBY);
}

void Load(int16_t motor_a, int16_t motor_b)
{
    GPIOB->BSRR = motor_a >= 0 ?
        (uint32_t)AIN1 | ((uint32_t)AIN2 << 16) :
        (uint32_t)AIN2 | ((uint32_t)AIN1 << 16);
    GPIOA->BSRR = motor_b >= 0 ?
        (uint32_t)BIN1 | ((uint32_t)BIN2 << 16) :
        (uint32_t)BIN2 | ((uint32_t)BIN1 << 16);
    PWM_SetA(motor_a >= 0 ? motor_a : -motor_a);
    TIM_SetCompare3(TIM1, motor_b >= 0 ? motor_b : -motor_b);
}

void Limit(int *motor_a, int *motor_b)
{
    if (*motor_a > PWM_MAX) *motor_a = PWM_MAX;
    if (*motor_a < PWM_MIN) *motor_a = PWM_MIN;
    if (*motor_b > PWM_MAX) *motor_b = PWM_MAX;
    if (*motor_b < PWM_MIN) *motor_b = PWM_MIN;
}
