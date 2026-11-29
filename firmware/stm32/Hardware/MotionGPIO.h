#ifndef MOTION_GPIO_H
#define MOTION_GPIO_H
#include "stm32f10x.h"
#define MOTION_ENABLE GPIO_Pin_0
#define MOTION_FORWARD GPIO_Pin_1
#define MOTION_REVERSE GPIO_Pin_2
#define MOTION_LEFT GPIO_Pin_3
#define MOTION_RIGHT GPIO_Pin_4
#define MOTION_HEARTBEAT GPIO_Pin_5
#define MOTION_TIMEOUT_MS 300U
#define IMU_TIMEOUT_MS 50U
void MotionGPIO_Init(void);
void MotionGPIO_Read(float *speed, float *turn);
uint8_t MotionGPIO_Enabled(void);
void MotionGPIO_Trip(void);
void MotionGPIO_IMUHealthy(void);
#endif