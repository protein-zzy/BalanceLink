# 固件和接线

简体中文 · [English](firmware.en.md)

## ESP32-S3

| 模块 | 引脚 |
|---|---|
| ST7789 240×240 | SCLK G12、MOSI G11、CS G10、DC G9、RST G18、BL G17 |
| USB UVC | 原生 USB D− G19、D+ G20 |
| 麦克风 | SCK G8、WS G16、SD G7、L/R G15（固件输出低） |
| I²S 功放 | BCLK G4、WS G5、DATA G6 |
| SDMMC | CLK G2、CMD G41、D0 G42、D1 G40、D2 G39、D3 G1 |
| STM32 UART | TX G21、RX G14 |
| 控制键 | BOOT G0、G13 低电平触发 |

已有项目板只写应用可以保留 Wi-Fi、已有动画和原分区。新板结合发布包中的引导和分区表，使用 ESP32-S3 目标。提供的固件不含第三方动画和音乐。相机缺席时上传录音，SD 未挂载时仍可播报。SD 依次尝试 4 位高速、4 位默认速度和 1 位默认速度，保持格式化开关关闭。

## STM32F103

采用当前项目的 MPU6500 与蓝牙构建目标。UART2 使用 PA2/PA3。超声 TRIG PA4、ECHO PA5。使用 ST-Link 和 STM32CubeProgrammer 时，BIN 写到 `0x08000000`，也可使用 HEX 中的地址。红外学习信息在 `0x0800FC00`，保留配置时使用按页擦写。

红外 1 选择 ESP32 串口控制，红外 2 选择蓝牙。方向与避障行为由 STM32 原有控制程序决定。联调时先验证串口、供电和传感器，再接回电机。
