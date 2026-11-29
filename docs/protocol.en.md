# ESP32 Local Network Protocol

[简体中文](protocol.md) · English

`GET /health` reports the listener status. `POST /v1/assist` requires `Content-Type: application/x-car-media`, an `X-Car-Token` header, and the exact `Content-Length`. The body consists of two little-endian unsigned 32-bit lengths, followed by the JPEG and 16 kHz mono PCM S16LE data. A JPEG is optional and may be up to 128 KiB. The recording may be up to 640,000 bytes.

The response uses `application/x-pcm-s16le` and contains up to 720,000 bytes of 24 kHz mono PCM S16LE. If speech output is disabled, the response body is empty. The optional `X-Car-Plan` header contains up to five comma-separated steps such as `F:120`. Each step lasts 20–200 ms. The service binds to one local IPv4 address.

An example model response follows.

```json
{"transcript":"Move forward a little","reply":"Okay.","steps":[{"action":"forward","duration_ms":120}],"expression":"mood_happy_01"}
```

The allowed actions are `forward`, `backward`, `turn_left`, `turn_right`, and `hold`, encoded as F, B, L, R, and N. Movement forwarding is off by default. Local test mode returns fixed audio and omits the plan.

The optional `X-Car-Expression` response header carries one allowlisted asset ID. The model can suggest mood, interaction, and egg clips. Device states are managed by the ESP32. The gateway can return `core_error_01` for unrecognized speech. Local test mode returns `mood_happy_01`. The expression field has no effect on movement. [Expression asset table](expressions.en.md)

For the serial link, connect ESP32 G21 (TX) to STM32 PA3 (RX), and STM32 PA2 (TX) to ESP32 G14 (RX). Connect the grounds. UART uses 115200 baud, 8N1. The handshake frame is `AIP\n`, and the STM32 replies with `?`. An action frame consists of `AI`, the action letter, and LF. An `@` response acknowledges receipt, while `!` indicates rejection. Verify physical movement on the vehicle using its sensors.
