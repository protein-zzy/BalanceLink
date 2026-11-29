# BalanceLink 小车联调

简体中文 · [English](README.en.md)

Windows 原生桌面中转软件，以及匹配的 ESP32-S3、STM32F103 固件源码。ESP32 通过局域网上传录音和可选照片，桌面程序处理模型回复，并按设置返回音频与动作计划。

## 开始使用

1. 在 Windows 10/11 上解压发布包到可写目录，双击 `BalanceLink.exe`。需要 .NET Framework 4.8 或更新的 4.x，常见受支持版本的 Windows 已包含。运行程序无需 Python。
2. 在 Windows 设置开启 2.4 GHz 移动热点。在「中转服务」选择热点的 IPv4 地址，常见为 `192.168.137.1`，端口默认 `8765`。
3. 先用「本机测试模式」启动服务。用手机连接 ESP32 的 `Car-Setup`，打开 `http://192.168.4.1/`，填写 Windows 热点信息以及软件显示的服务地址和设备令牌。需要重新配网时，按住 G13 重启，再松开。配网热点密码见 ESP32 的 USB 串口启动日志。
4. 按 BOOT 后说一句话并停顿约两秒。软件可以在两次启动之间切换本机测试和模型模式。测试模式返回三声提示音，适合验证设备到电脑到功放的通路。
5. 在「模型配置」填写服务 URL、模型和凭证，保存后重新启动监听。上游接口和局域网监听相互独立，模型可位于云端或本地。

如果笔记本能打开 `http://监听地址:8765/health` 而热点客户端打不开，检查 Windows 防火墙是否允许从热点子网访问该地址的 TCP 8765。旧版 Python 中转使用同一个端口时，先关闭旧进程。

## 模型配置

| 接入方式 | 必填 | 图片和语音 |
|---|---|---|
| 方舟 · 录音直传 | Chat Completions 完整 URL、模型 ID 或接入点 ID、方舟 Key | WAV 直接作为音频输入，可选附加 JPEG。默认模型 `doubao-seed-2-0-lite-260428` |
| OpenAI 兼容 · 先转写 | Chat Completions 完整 URL、聊天模型 ID、转写完整 URL、转写模型 ID | 将 WAV 以 multipart 发送给转写接口，再将文字和可选 JPEG 一起送给聊天模型。关闭照片选项可用纯文本模型 |
| 豆包语音合成 | 单独打开播报并配置语音 Key、音色 ID 和资源 ID | 只合成模型回复字段，返回 24 kHz 单声道 PCM |

兼容配置可填 `http://127.0.0.1:11434/v1/chat/completions` 等本机端点，转写可以来自另一个服务。兼容端点是否接受照片由对应模型决定，模型端要能返回约定 JSON。公网 URL 使用 HTTPS。界面的「测试模型连接」只发一条文本请求。两条模型路线都通过本机模拟服务自检，真实账号调用依赖服务权限和凭证。

多套配置保存在程序同目录的 `carlink.local.json`。复制软件目录并保留该文件即可迁移设备令牌和配置。文件包含本地凭证，公共发布时不带它。「导入旧网关配置」可以导入旧版 `gateway.local.json`，包含原设备令牌，ESP32 已配置的地址不变时可沿用。

软件默认关闭动作下发。需要启用时，在设备令牌有效、动作格式合法、STM32 处于对应控制模式的情况下才会下发。实时动作和测试通路的细节见 [设备协议](docs/protocol.md)。

## 外观与主题包

打开「外观」即可切换内置主题、编辑配色、添加背景图和背景音乐。可以覆盖当前自定义主题，也可另存到主题库。背景音乐独立于 ESP32 功放，由电脑播放。导入后默认静音，可手动启用预览。

发布包内的 `Coast.cltheme` 是可编辑示例。导入后可以在软件内修改，也可用 ZIP 工具编辑清单和素材。格式、尺寸和迁移规则见 [主题包规范](docs/themes.md)。

## 固件

ESP32 可根据对话状态和模型回复，从 SD 卡选播表情动图。制作素材时使用 [表情编号与安装表](docs/expressions.md) 中的文件 ID。

| 设备 | 文件 | 已适配 |
|---|---|---|
| ESP32-S3 | `firmware/esp32/screen_player.bin` | ST7789、G8 麦克风、USB UVC、I²S 功放、BOOT 对话、G13 切换、Wi-Fi 配网、4 位 SDMMC 和降档重试 |
| STM32F103 | `firmware/stm32/BalanceLink-STM32F103.bin` 或 `.hex` | MPU6500、蓝牙、红外、超声、OLED、TB6612 控制和 ESP32 UART |

发布包内，已有匹配分区表的 ESP32 更新应用时写 **`0x10000`**。全新 ESP32 另外写 `bootloader.bin` 到 `0x0`，`partition-table.bin` 到 `0x8000`。固件目标为当前项目的 ESP32-S3 16 MB 板型，缺少片内动画时仍可显示 SD 动画或摄像头。STM32 的 BIN 起始地址为 **`0x08000000`**，HEX 已包含地址。保留 STM32 红外学习区时避免整片擦除。烧录与接线见 [固件说明](docs/firmware.md)。

## 从源码构建

- 桌面程序在 Windows 64 位 PowerShell 7 中运行 `./desktop/build.ps1`，编译后自动执行 UI、局域网协议和两种模型的模拟测试。
- ESP32 在已激活的 **ESP-IDF 6.1** 环境中运行 `./firmware/esp32/build.ps1 -IdfPath <ESP-IDF目录>`。项目包含锁定版本的 USB Host/UVC 组件。构建在临时目录中进行，便于放在非 ASCII 路径下的 Windows 工作区使用。
- STM32 运行 `./firmware/stm32/build-gcc.ps1 -Mpu6500 -Bluetooth`。默认查找 STM32Cube 安装的 Arm GNU 工具链，也可通过 `-ToolchainRoot` 传入包含工具链版本目录的父目录。
- 在已激活的 ESP-IDF 环境运行 `./build-all.ps1 -IdfPath <ESP-IDF目录>` 可一起构建。输出到 `release/`，脚本不会写入硬件。

GitHub 源码包包含桌面自检工作流及固件源码。BalanceLink 原创部分采用 [MIT 许可证](LICENSE)。上游组件和既有 STM32 源码适用各自的许可证，详见[第三方声明](THIRD_PARTY.md)。
