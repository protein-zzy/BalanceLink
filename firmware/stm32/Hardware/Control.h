#ifndef __CONTROL_H
#define __CONTROL_H
void Control_StartPolling(void);
int Vertical(float med, float angle, float gyro);
float Velocity(float target, int left, int right);
int Turn(int gyro, float target);
#endif
