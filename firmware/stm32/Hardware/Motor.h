#ifndef MOTOR_H
#define MOTOR_H

#include "stm32f10x.h"

void Motor_Init(void);
void Motor_Disable(void);
void Motor_Enable(void);
void Load(int16_t motor_a, int16_t motor_b);
void Limit(int *motor_a, int *motor_b);

#endif
