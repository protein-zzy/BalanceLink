# ESP32 Expression Asset IDs

[简体中文](expressions.md) · English

Use the reference number to organize artwork. The ESP32 looks up `file ID.anm` on the SD card. For example, A01 is `expressions/core/core_idle_01.anm`, relative to the card root.

| Ref. | File ID | State and trigger | Playback | SD directory |
|---|---|---|---|---|
| A01 | `core_idle_01` | Idle. The default after leaving dialogue or finishing a single turn | Loop | `expressions/core/` |
| A02 | `core_wake_01` | Wake. BOOT starts dialogue, or a long G13 press starts one turn | Once | `expressions/core/` |
| A03 | `core_listen_01` | Listen. Wait for speech or the end-of-sentence pause | Loop | `expressions/core/` |
| A04 | `core_think_01` | Think. Wait for the gateway response after submitting the recording | Loop | `expressions/core/` |
| A05 | `core_speak_01` | Speak. The amplifier plays the PCM reply | Loop | `expressions/core/` |
| A06 | `core_busy_01` | Busy. The ESP32 processes movement steps and STM32 acknowledgments | Loop | `expressions/core/` |
| A07 | `core_success_01` | Success. A successful turn with no more specific one-shot reaction | Once | `expressions/core/` |
| A08 | `core_error_01` | Error or no speech. For example, missing transcription, failed upload, or rejected movement | Once | `expressions/core/` |
| B01 | `mood_bored_01` | Daydream. The model selects it when the dialogue explicitly calls for this state | Loop until the next state | `expressions/mood/` |
| B02 | `mood_sleep_01` | Sleep. The model selects it when the dialogue calls for a sleeping expression | Loop until the next state | `expressions/mood/` |
| B03 | `mood_happy_01` | Happy. A positive reaction from the model or local test mode | Once | `expressions/mood/` |
| B04 | `mood_sorry_01` | Sorry or comforting. The model selects it for such replies | Once | `expressions/mood/` |
| C01 | `proactive_notify_01` | Notification. The model reply is a reminder or notice | Once | `expressions/proactive/` |
| C02 | `proactive_confirm_01` | Confirmation. Show after the model asks for explicit confirmation | Loop until the next state | `expressions/proactive/` |
| C03 | `proactive_followup_01` | Follow-up. Show after the model asks another question | Loop until the next state | `expressions/proactive/` |
| D01 | `transition_blink_01` | Blink. Can play when switching between two looping states | Once, 200–300 ms | `expressions/transition/` |
| E01 | `egg_birthday_01` | Birthday. Triggered by an explicit birthday context | Once | `expressions/eggs/` |
| E02 | `egg_newyear_01` | New Year or holiday. Triggered by an explicit holiday context | Once | `expressions/eggs/` |
| E03 | `egg_praise_01` | Praise. Can play when the user explicitly compliments the vehicle | Once | `expressions/eggs/` |
| E04 | `egg_longtime_01` | Reunion. Triggered when the dialogue explicitly mentions a long absence | Once | `expressions/eggs/` |

## Creating and installing assets

- Target **240 × 240** square animations. Start with group A. Join the beginning and end of each loop smoothly and give one-shot clips a clear ending pose. Aim for 200–300 ms total for D01.
- The ESP32 uses the existing **ANM1 / RGB332** format. Name source GIFs or animated WebP files after the file IDs and convert them with the tool below. Conversion uses Python and Pillow. The gateway desktop app runs independently of Python.

```powershell
python -m pip install Pillow
python tools/prepare_expressions.py .\animation-assets .\sd-staging
```

- Copy `sd-staging/expressions` to the card root. The player loads eggs on demand from `expressions/eggs/`. The regular slideshow still uses `IPS/`. Missing or invalid expression assets are skipped.
- BOOT dialogue can listen for the next turn during a confirmation or follow-up. B01 and B02 only affect the display. C01 is generated during interaction and has no scheduling feature. E04 is based on the dialogue and does not track time away.

The ESP32 drives group A. BalanceLink may return one ID from groups B, C, or E with a model reply. The speaking loop takes priority during audio playback. One-shot moods and eggs are played after the voice reply. An acknowledged movement plan confirms receipt by the control board. The expression does not measure physical movement. [Device protocol](protocol.en.md)
