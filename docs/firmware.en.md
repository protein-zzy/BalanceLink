# Firmware and Wiring

[简体中文](firmware.md) · English

## ESP32-S3

| Module | Pins |
|---|---|
| ST7789 240 × 240 | SCLK G12, MOSI G11, CS G10, DC G9, RST G18, BL G17 |
| USB UVC | Native USB D− G19, D+ G20 |
| Microphone | SCK G8, WS G16, SD G7, L/R G15 (driven low by the firmware) |
| I²S amplifier | BCLK G4, WS G5, DATA G6 |
| SDMMC | CLK G2, CMD G41, D0 G42, D1 G40, D2 G39, D3 G1 |
| STM32 UART | TX G21, RX G14 |
| Buttons | BOOT G0, active-low G13 |

Updating only the application on an existing project board preserves Wi-Fi configuration, stored animations, and the partition layout. For a new ESP32-S3 board, use the bootloader and partition table from the release package. Third-party animations and music are outside the release. The ESP32 can upload recordings without a camera and play voice replies without a mounted SD card. For SD, it tries 4-bit high speed, 4-bit default speed, and finally 1-bit default speed. Automatic formatting remains disabled.

## STM32F103

The build enables MPU6500 and Bluetooth for this project. UART2 uses PA2 and PA3. The ultrasonic sensor uses PA4 for TRIG and PA5 for ECHO. With ST-Link and STM32CubeProgrammer, write the BIN at `0x08000000`, or use the addresses embedded in the HEX. Learned IR keys are stored at `0x0800FC00`. Use page erase when preserving those settings.

IR key 1 selects ESP32 serial control. IR key 2 selects Bluetooth. The existing STM32 control logic handles direction and obstacle avoidance. Verify serial communication, power, and sensors before reconnecting the motors.
