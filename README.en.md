# BalanceLink Vehicle Integration

[简体中文](README.md) · English

BalanceLink is a native Windows gateway for the ESP32-S3 and STM32F103 in this project. The ESP32 uploads a recording and, when available, a photo over the local network. BalanceLink calls the selected model and can return a voice reply and a movement plan.

## Getting started

1. Extract the Windows release into a writable folder and run `BalanceLink.exe`. It runs on Windows 10 or 11 with .NET Framework 4.8 or a later 4.x version. Python is unnecessary at runtime.
2. Turn on the 2.4 GHz Windows mobile hotspot. On **Gateway** (中转服务), select the hotspot IPv4 address, typically `192.168.137.1`. The default port is `8765`.
3. Enable **Local test mode** (本机测试模式) and start the service. Connect a phone to the ESP32’s `Car-Setup` network, open `http://192.168.4.1/`, and enter the Windows hotspot details, the displayed service URL, and the device token. To reopen provisioning, hold G13 while restarting the ESP32 and then release it. The access point password appears in the ESP32’s USB serial startup log.
4. Press BOOT, speak a sentence, then pause for about two seconds. In local test mode, BalanceLink returns three tones to check the round trip from the ESP32 to the PC and back to the speaker.
5. On **Model configuration** (模型配置), enter the service URLs, model IDs, and credentials. Save and restart the listener to use the new settings. Upstream models can run in the cloud or on a local server.

If the PC can open `http://<listener-ip>:8765/health` but hotspot clients cannot, check the Windows Firewall rule for incoming TCP 8765 from the hotspot subnet. Stop the legacy Python gateway if it is using the same port.

## Model configuration

| Connection type | Required settings | Media handling |
|---|---|---|
| Ark direct audio | Full Chat Completions URL, model or endpoint ID, and Ark API key | Sends WAV directly and can include JPEG. The default model is `doubao-seed-2-0-lite-260428` |
| OpenAI-compatible with transcription | Full Chat Completions URL and model ID, plus the transcription URL and model ID | Sends WAV as a multipart request to the transcription service, then sends text and an optional JPEG to the chat model. Disable photo input for text-only models |
| Doubao text-to-speech | Enable speech output and provide a speech key, speaker ID, and resource ID | Synthesizes only the reply text and returns 24 kHz mono PCM |

A compatible chat model can run on a local endpoint such as `http://127.0.0.1:11434/v1/chat/completions`, with transcription hosted separately. For photos, choose a model that accepts image input. The chat model needs to return the prescribed JSON. Public endpoints use HTTPS. **Test model connection** sends a text request. Both model paths have local fixture coverage. Live provider calls require valid credentials and account permissions.

Profiles are saved in `carlink.local.json` beside the program. Copying the application folder with that file carries the profiles and device token to another PC. The file contains credentials and should stay out of public releases. **Import legacy gateway settings** can load the old `gateway.local.json` and its token. When the address stays the same, the ESP32 can keep its existing network configuration.

Movement forwarding is disabled by default. Forwarding requires a valid device token and a well-formed plan. The STM32 must also be in the appropriate control mode to accept it. [Device protocol](docs/protocol.en.md)

## Appearance and theme packs

Open **Appearance** (外观) to choose a built-in theme, edit colors, or add a background image and music. You can overwrite a custom theme or save a copy in the theme library. Theme music plays on the PC independently of the ESP32 speaker. Imported themes are muted by default and can be previewed with music manually.

The release includes an editable example, `Coast.cltheme`. Edit it in BalanceLink or unpack it with a ZIP tool to modify the manifest and media. [Theme pack specification](docs/themes.en.md)

## Firmware

The ESP32 selects expression clips from the SD card based on its dialogue state and the model reply. Use the file IDs in the [expression asset table](docs/expressions.en.md) when creating animations.

| Device | Release file | Supported hardware and functions |
|---|---|---|
| ESP32-S3 | `firmware/esp32/screen_player.bin` | ST7789 display, GPIO8 microphone, USB UVC, I²S amplifier, BOOT dialogue, G13 switching, Wi-Fi provisioning, and SDMMC fallback |
| STM32F103 | `firmware/stm32/BalanceLink-STM32F103.bin` or `.hex` | MPU6500, Bluetooth, IR, ultrasonic sensor, OLED, TB6612 control, and ESP32 UART |

For an ESP32 that already has the matching partition table, write the application at **`0x10000`**. For a new board, also write `bootloader.bin` at `0x0` and `partition-table.bin` at `0x8000`. This build targets the project's 16 MB ESP32-S3. SD animations and the camera remain available without the onboard animation asset. For the STM32, the BIN starts at **`0x08000000`**. The HEX already includes the addresses. Use page erase rather than chip erase if you need to retain learned IR keys. [Firmware and wiring](docs/firmware.en.md)

## Building from source

- Run `./desktop/build.ps1` in 64-bit PowerShell 7 on Windows. The script builds the desktop program and runs the UI, device protocol, and local model fixture tests.
- From an activated **ESP-IDF 6.1** environment, run `./firmware/esp32/build.ps1 -IdfPath <ESP-IDF directory>`. The project includes pinned USB Host/UVC components. The script stages the build in a temporary directory to support Windows workspaces with non-ASCII paths.
- Run `./firmware/stm32/build-gcc.ps1 -Mpu6500 -Bluetooth` to build the STM32 firmware. It looks for the GNU Arm toolchain installed by STM32Cube. Use `-ToolchainRoot` to select the parent directory containing the toolchain version folders.
- To build all three targets, run `./build-all.ps1 -IdfPath <ESP-IDF directory>` from the activated ESP-IDF environment. Files are written to `release/`. The scripts do not flash the hardware.

The GitHub source package includes both firmware projects and a desktop test workflow. Original BalanceLink work is licensed under the [MIT License](LICENSE). Upstream components and existing STM32 source code are covered by their respective licenses. See the [third-party notices](THIRD_PARTY.en.md).
