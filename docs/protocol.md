# ESP32 局域网接口

简体中文 · [English](protocol.en.md)

`GET /health` 返回监听服务状态。`POST /v1/assist` 需要 `Content-Type: application/x-car-media`、`X-Car-Token` 和精确的 `Content-Length`。请求体依次为两个小端无符号 32 位长度、JPEG 数据、16 kHz 单声道 PCM S16LE。JPEG 可为空且上限为 128 KiB，录音上限 640000 字节。

响应为 `application/x-pcm-s16le`，内容是 24 kHz 单声道 PCM S16LE，长度最多 720000 字节。未启用播报时返回零长度。响应头 `X-Car-Plan` 可带最多 5 步，每步为 `F:120` 等格式，由逗号分隔，时长限 20–200 ms。服务绑定单个本机 IPv4。

模型回复格式如下。

```json
{"transcript":"向前一点","reply":"收到。","steps":[{"action":"forward","duration_ms":120}],"expression":"mood_happy_01"}
```

允许的动作是 `forward`、`backward`、`turn_left`、`turn_right`、`hold`，分别编码为 F、B、L、R、N。动作默认关闭。本机测试回应固定音频且不带计划。

可选的 `X-Car-Expression` 响应头仅携带白名单中的表情文件 ID。模型可选情绪、主动交互和彩蛋；设备状态由 ESP32 维护。网关可在没听懂时返回 `core_error_01`，本机测试附带 `mood_happy_01`。表情字段不参与运动控制。[表情编号表](expressions.md)

ESP32 从 G21 TX 向 STM32 PA3 RX 发送数据，STM32 PA2 TX 返回 ESP32 G14 RX，两板共地。UART 为 115200 8N1。握手帧为 `AIP\\n`，回 `?`。动作帧为 `AI` 加方向字母与 LF，回 `@` 表示已接收，`!` 表示拒绝。行程执行情况由实车和传感器验证。
