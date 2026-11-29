#ifndef MOTION_UART_H
#define MOTION_UART_H

#include "stm32f10x.h"

typedef enum { MOTION_DISABLED, MOTION_REMOTE, MOTION_SONAR, MOTION_STANDALONE, MOTION_BLUETOOTH_REMOTE } MotionMode;

void MotionUART_Init(void);
void MotionUART_Poll(void);
void MotionUART_SelectMode(MotionMode mode);
MotionMode MotionUART_GetMode(void);
void MotionUART_Read(float *speed, float *turn);
uint8_t MotionUART_Enabled(void);
void MotionUART_Trip(void);
void MotionUART_IMUHealthy(uint8_t upright);
void MotionUART_IMUInvalid(void);
uint32_t MotionUART_Millis(void);
void MotionUART_ReportDistance(int32_t millimeters);

#endif
