#include "stm32f10x.h"
#include "Motor.h"
#include "Encoder.h"
#include "mpu6050.h"
#include "inv_mpu.h"
#include "Exti.h"
#include "MotionUART.h"
#include "Sonar.h"
#include "Panel.h"
#include "Control.h"

volatile uint32_t firmware_stage;
volatile uint32_t mpu_init_status;
volatile uint8_t mpu_probe_id[4];
extern volatile uint8_t imu_raw_mode;

static uint32_t StartMPU(void)
{
    for (uint8_t swapped = 0; swapped < 2; ++swapped) {
        MPU_IIC_SetPins(swapped);
        MPU_IIC_Init();
        for (uint8_t address = 0x68; address <= 0x69; ++address) {
            uint8_t id = 0;
            uint8_t index = 2 * swapped + address - 0x68;
            if (MPU_Read_Len(address, MPU_DEVICE_ID_REG, 1, &id) != 0) id = 0xFF;
            mpu_probe_id[index] = id;
            if (id == MPU_EXPECTED_ID) {
                MPU_ADDR = address;
#ifdef IMU_MPU6500
                /* This module has been verified in raw six-axis mode. */
                if (MPU_Write_Byte(MPU_PWR_MGMT1_REG, 0x01) ||
                    MPU_Write_Byte(MPU_PWR_MGMT2_REG, 0x00) ||
                    MPU_Write_Byte(MPU_INT_EN_REG, 0x00) ||
                    MPU_Write_Byte(MPU_USER_CTRL_REG, 0x00) ||
                    MPU_Write_Byte(MPU_FIFO_EN_REG, 0x00) ||
                    MPU_Set_Gyro_Fsr(3) || MPU_Set_Accel_Fsr(0) ||
                    MPU_Set_Rate(100) ||
                    MPU_Write_Byte(MPU_INTBP_CFG_REG, 0x00) ||
                    MPU_Write_Byte(MPU_INT_EN_REG, 0x01)) return 3;
                imu_raw_mode = 1;
                return 0;
#else
                if (MPU_Init()) return 1;
                uint32_t status = mpu_dmp_init();
                if (status) {
                    if (MPU_Init()) return 2;
                    MPU_Set_Rate(100);
                    MPU_Write_Byte(MPU_INT_EN_REG, 0x01);
                    MPU_Write_Byte(MPU_INTBP_CFG_REG, 0x00);
                    imu_raw_mode = 1;
                    return 0;
                }
                imu_raw_mode = 0;
                return MPU_Write_Byte(MPU_INTBP_CFG_REG, 0);
#endif
            }
        }
    }
    return 0x20;
}

int main(void)
{
    SystemCoreClockUpdate();
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
    Motor_Init();
    firmware_stage = 1;
    Encoder_Init();
    MotionUART_Init();
    Sonar_Init();
    Panel_Init();
    firmware_stage = 2;

    uint32_t retry_at = 0;
    while (1) {
        uint32_t now = MotionUART_Millis();
        if (SystemCoreClock != 72000000) {
            mpu_init_status = 0x100;
        } else if (firmware_stage == 2 && (int32_t)(now - retry_at) >= 0) {
            mpu_init_status = StartMPU();
            retry_at = MotionUART_Millis() + 1000;
            if (!mpu_init_status) {
                if (imu_raw_mode) Control_StartPolling();
                else MPU6050_EXTI_Init();
                firmware_stage = 3;
            }
        }
        MotionUART_Poll();
        Sonar_Poll();
        Panel_Poll();
        __WFI();
    }
}
