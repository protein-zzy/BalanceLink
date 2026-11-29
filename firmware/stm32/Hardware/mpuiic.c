#include "mpuiic.h"
#include "Delay.h"

static uint16_t scl = GPIO_Pin_10;
static uint16_t sda = GPIO_Pin_11;

void MPU_IIC_SetPins(u8 swapped)
{
    scl = swapped ? GPIO_Pin_11 : GPIO_Pin_10;
    sda = swapped ? GPIO_Pin_10 : GPIO_Pin_11;
}

void MPU_IIC_Init(void)
{
    GPIO_InitTypeDef gpio;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    GPIOB->BSRR = scl | sda;
    gpio.GPIO_Pin = scl | sda;
    gpio.GPIO_Mode = GPIO_Mode_Out_OD;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOB, &gpio);

    /* Recover a slave that held SDA low after an interrupted transfer. */
    GPIOB->BSRR = sda;
    for (int pulse = 0; pulse < 9; ++pulse) {
        GPIOB->BRR = scl;
        Delay_us(10);
        GPIOB->BSRR = scl;
        Delay_us(10);
    }
    GPIOB->BRR = sda;
    Delay_us(10);
    GPIOB->BSRR = scl;
    Delay_us(10);
    GPIOB->BSRR = sda;
    Delay_us(10);
}

void MPU_IIC_Delay(void)
{
    Delay_us(10);
}

void MPU_IIC_Start(void)
{
    GPIOB->BSRR = sda;
    MPU_IIC_Delay();
    GPIOB->BSRR = scl;
    MPU_IIC_Delay();
    GPIOB->BRR = sda;
    MPU_IIC_Delay();
    GPIOB->BRR = scl;
}

void MPU_IIC_Stop(void)
{
    GPIOB->BRR = scl | sda;
    MPU_IIC_Delay();
    GPIOB->BSRR = scl;
    MPU_IIC_Delay();
    GPIOB->BSRR = sda;
    MPU_IIC_Delay();
}

u8 MPU_IIC_Wait_Ack(void)
{
    GPIOB->BSRR = sda;
    MPU_IIC_Delay();
    GPIOB->BSRR = scl;
    MPU_IIC_Delay();
    u8 nack = (GPIOB->IDR & sda) != 0;
    GPIOB->BRR = scl;
    return nack;
}

static void WriteBit(u8 high)
{
    if (high) GPIOB->BSRR = sda;
    else GPIOB->BRR = sda;
    MPU_IIC_Delay();
    GPIOB->BSRR = scl;
    MPU_IIC_Delay();
    GPIOB->BRR = scl;
}

void MPU_IIC_Ack(void)
{
    WriteBit(0);
}

void MPU_IIC_NAck(void)
{
    WriteBit(1);
}

void MPU_IIC_Send_Byte(u8 byte)
{
    for (int bit = 7; bit >= 0; --bit) WriteBit((byte >> bit) & 1);
}

u8 MPU_IIC_Read_Byte(unsigned char ack)
{
    u8 byte = 0;
    GPIOB->BSRR = sda;
    for (int bit = 0; bit < 8; ++bit) {
        MPU_IIC_Delay();
        GPIOB->BSRR = scl;
        MPU_IIC_Delay();
        byte = (byte << 1) | ((GPIOB->IDR & sda) != 0);
        GPIOB->BRR = scl;
    }
    WriteBit(!ack);
    return byte;
}
