#include "stm32f10x.h"
#include "Control.h"
#include "inv_mpu.h"
#include "mpu6050.h"
#include "Motor.h"
#include "Encoder.h"
#include "MotionUART.h"
#include <math.h>

/* Starting values only: verify polarity and retune for the actual chassis. */
float Med_Angle = -2.90f;
float Vertical_Kp = 540.0f, Vertical_Kd = 1.8f;
float Velocity_Kp = 0.3f, Velocity_Ki = 0.0015f;
float Turn_Kp = 40.0f, Turn_Kd = 0.0f;
float Pitch, Roll, Yaw;
short gyrox, gyroy, gyroz;
int Encoder_Left, Encoder_Right;
int PWM_MAX = 5000, PWM_MIN = -5000;
int MOTO1, MOTO2;
volatile uint32_t imu_samples;
volatile uint32_t imu_poll_ticks, imu_read_errors, imu_not_ready;
volatile uint8_t imu_raw_mode;
static float speed_integral, filtered_error;
static float target_speed, target_turn;
static float raw_pitch, raw_roll, raw_yaw;
static uint32_t raw_imu_timestamp;
static uint8_t raw_imu_ready;
/* Mirrored encoders normally need opposite signs; verify on your wiring. */
#define LEFT_ENCODER_SIGN 1
#define RIGHT_ENCODER_SIGN (-1)

static uint8_t RawAttitude(float *pitch, float *roll, float *yaw)
{
    uint8_t data[15];
    if (MPU_Read_Len(MPU_ADDR, MPU_INT_STA_REG, sizeof(data), data)) return 1;
    if (!(data[0] & 1U)) return 2;
    int16_t ax = (int16_t)((data[1] << 8) | data[2]);
    int16_t ay = (int16_t)((data[3] << 8) | data[4]);
    int16_t az = (int16_t)((data[5] << 8) | data[6]);
    gyrox = (int16_t)((data[9] << 8) | data[10]);
    gyroy = (int16_t)((data[11] << 8) | data[12]);
    gyroz = (int16_t)((data[13] << 8) | data[14]);

    uint32_t now = MotionUART_Millis();
    float dt = raw_imu_ready ? (now - raw_imu_timestamp) / 1000.0f : 0.01f;
    if (dt < 0.001f || dt > 0.05f) dt = 0.01f;
    raw_imu_timestamp = now;

    float accel_roll = atan2f((float)ay, (float)az) * 57.29578f;
    float accel_pitch = atan2f((float)-ax,
        sqrtf((float)ay * ay + (float)az * az)) * 57.29578f;
    if (!raw_imu_ready) {
        raw_roll = accel_roll;
        raw_pitch = accel_pitch;
        raw_yaw = 0.0f;
        raw_imu_ready = 1;
    }

    raw_roll = 0.98f * (raw_roll + gyrox / 16.4f * dt) + 0.02f * accel_roll;
    raw_pitch = 0.98f * (raw_pitch + gyroy / 16.4f * dt) + 0.02f * accel_pitch;
    raw_yaw += gyroz / 16.4f * dt;
    *pitch = raw_pitch;
    *roll = raw_roll;
    *yaw = raw_yaw;
    return 0;
}

static void ResetMotion(void)
{
    speed_integral = 0;
    filtered_error = 0;
    target_speed = 0;
    target_turn = 0;
    MOTO1 = MOTO2 = 0;
    Load(0, 0);
}

static float Approach(float value, float target, float step)
{
    if (value < target) return (target - value > step) ? value + step : target;
    return (value - target > step) ? value - step : target;
}

static void Control_Sample(void)
{
    float speed, turn, velocity;
    int pwm;
    uint32_t mask;
    uint8_t attitude_error = imu_raw_mode ?
        RawAttitude(&Pitch, &Roll, &Yaw) :
        mpu_dmp_get_data(&Pitch, &Roll, &Yaw);
    if (imu_raw_mode && attitude_error == 2) {
        ++imu_not_ready;
        return;
    }
    if (attitude_error != 0 ||
        (!imu_raw_mode && MPU_Get_Gyroscope(&gyrox, &gyroy, &gyroz) != 0)) {
        ++imu_read_errors;
        MotionUART_IMUInvalid();
        ResetMotion();
        return;
    }
    float pitch_error = Pitch - Med_Angle;
    /* These comparisons also reject NaN. */
    if (!(pitch_error >= -40.0f && pitch_error <= 40.0f) ||
        !(Roll >= -40.0f && Roll <= 40.0f)) {
        MotionUART_IMUInvalid();
        ResetMotion();
        return;
    }
    Encoder_Left = LEFT_ENCODER_SIGN * Read_Speed(3);
    Encoder_Right = RIGHT_ENCODER_SIGN * Read_Speed(2);
    ++imu_samples;
    MotionUART_IMUHealthy(pitch_error >= -5.0f && pitch_error <= 5.0f);
    if (!MotionUART_Enabled()) {
        ResetMotion();
        return;
    }
    MotionUART_Read(&speed, &turn);
    target_speed = Approach(target_speed, speed, 1.0f);
    target_turn = Approach(target_turn, turn, 10.0f);
    velocity = Velocity(target_speed, Encoder_Left, Encoder_Right);
    /* On this chassis a negative pitch error requires forward wheel torque. */
    pwm = (int)(-Vertical(Med_Angle, Pitch, gyroy) - Vertical_Kp * velocity);
    MOTO1 = pwm - Turn(gyroz, target_turn);
    MOTO2 = pwm + Turn(gyroz, target_turn);
    Limit(&MOTO1, &MOTO2);
    /* Prevent a watchdog trip between the final gate and PWM writes. */
    mask = __get_PRIMASK();
    __disable_irq();
    if (MotionUART_Enabled()) {
        Load(MOTO1, MOTO2);
        Motor_Enable();
    }
    else ResetMotion();
    __set_PRIMASK(mask);
}

void EXTI1_IRQHandler(void)
{
    if (EXTI_GetITStatus(EXTI_Line1) == RESET) return;
    EXTI_ClearITPendingBit(EXTI_Line1);
    Control_Sample();
}

void TIM3_IRQHandler(void)
{
    if (TIM_GetITStatus(TIM3, TIM_IT_Update) == RESET) return;
    TIM_ClearITPendingBit(TIM3, TIM_IT_Update);
    ++imu_poll_ticks;
    Control_Sample();
}

void Control_StartPolling(void)
{
    TIM_TimeBaseInitTypeDef timer;
    NVIC_InitTypeDef irq;
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);
    TIM_TimeBaseStructInit(&timer);
    timer.TIM_Prescaler = 7199;
    timer.TIM_Period = 99; /* 100 Hz at 72 MHz. */
    TIM_TimeBaseInit(TIM3, &timer);
    TIM_ClearITPendingBit(TIM3, TIM_IT_Update);
    TIM_ITConfig(TIM3, TIM_IT_Update, ENABLE);
    irq.NVIC_IRQChannel = TIM3_IRQn;
    irq.NVIC_IRQChannelPreemptionPriority = 2;
    irq.NVIC_IRQChannelSubPriority = 0;
    irq.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&irq);
    TIM_Cmd(TIM3, ENABLE);
}

int Vertical(float med, float angle, float gyro)
{
    return (int)(Vertical_Kp * (angle - med) + Vertical_Kd * gyro);
}

float Velocity(float target, int left, int right)
{
    float error = (left + right) - target;
    filtered_error = 0.3f * error + 0.7f * filtered_error;
    speed_integral += filtered_error;
    if (speed_integral > 10000.0f) speed_integral = 10000.0f;
    if (speed_integral < -10000.0f) speed_integral = -10000.0f;
    return Velocity_Kp * filtered_error + Velocity_Ki * speed_integral;
}

int Turn(int gyro, float target)
{
    return (int)(Turn_Kd * gyro + Turn_Kp * target);
}
