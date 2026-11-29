# ESP32 表情制作与编号

简体中文 · [English](expressions.en.md)

编号用于命名制作任务。ESP32 按「文件 ID」找动图，SD 上的文件名为 `文件 ID.anm`。例如 A01 对应 `expressions/core/core_idle_01.anm`。路径从 SD 卡根目录开始。

| 编号 | 文件 ID | 状态与触发条件 | 播放 | SD 子目录 |
|---|---|---|---|---|
| A01 | `core_idle_01` | 待机。退出对话后或单轮结束时的默认画面 | 循环 | `expressions/core/` |
| A02 | `core_wake_01` | 唤醒。BOOT 开始对话或 G13 长按开始单轮 | 一次 | `expressions/core/` |
| A03 | `core_listen_01` | 倾听。等待说话或检测句末停顿 | 循环 | `expressions/core/` |
| A04 | `core_think_01` | 思考。媒体提交后等待中转响应 | 循环 | `expressions/core/` |
| A05 | `core_speak_01` | 说话。功放播放回复 PCM | 循环 | `expressions/core/` |
| A06 | `core_busy_01` | 执行中。ESP32 向 STM32 处理动作计划和回执 | 循环 | `expressions/core/` |
| A07 | `core_success_01` | 完成。本轮成功结束且没有更具体的一次性表情 | 一次 | `expressions/core/` |
| A08 | `core_error_01` | 出错或没听懂。可在转写为空、上传失败或动作被拒时显示 | 一次 | `expressions/core/` |
| B01 | `mood_bored_01` | 发呆。对话明确进入发呆状态时由模型选择 | 循环至下一状态 | `expressions/mood/` |
| B02 | `mood_sleep_01` | 睡觉。对话明确进入睡眠表现时由模型选择 | 循环至下一状态 | `expressions/mood/` |
| B03 | `mood_happy_01` | 开心。模型选择的正向回应。本机测试模式也可触发 | 一次 | `expressions/mood/` |
| B04 | `mood_sorry_01` | 抱歉或安慰。模型选择的对应回应 | 一次 | `expressions/mood/` |
| C01 | `proactive_notify_01` | 提醒。回复内容属于提醒或通知 | 一次 | `expressions/proactive/` |
| C02 | `proactive_confirm_01` | 等待确认。模型提出确认问题后显示 | 循环至下一状态 | `expressions/proactive/` |
| C03 | `proactive_followup_01` | 多轮追问。模型提出后续问题后显示 | 循环至下一状态 | `expressions/proactive/` |
| D01 | `transition_blink_01` | 眨眼。两个循环状态切换时可插入 | 一次，200–300 ms | `expressions/transition/` |
| E01 | `egg_birthday_01` | 生日。对话明确触发生日语境 | 一次 | `expressions/eggs/` |
| E02 | `egg_newyear_01` | 新年或节日。对话明确触发节日语境 | 一次 | `expressions/eggs/` |
| E03 | `egg_praise_01` | 被夸奖。用户明确夸奖小车时可触发 | 一次 | `expressions/eggs/` |
| E04 | `egg_longtime_01` | 久别重逢。对话明确提到好久不见时可触发 | 一次 | `expressions/eggs/` |

## 制作与安装

- 生成正方形动图，目标 **240 × 240**。建议先制作 A 组。循环动图首尾动作要能接上，一次性动图做出清晰的收尾姿态。D01 的整段素材建议做在 200–300 ms。
- ESP32 用已有的 **ANM1 / RGB332** 播放格式。GIF 或动 WebP 可用下方命令批量转换，源文件名应与「文件 ID」一致。转换工具需要 Python 和 Pillow，桌面中转程序无需 Python。

```powershell
python -m pip install Pillow
python tools/prepare_expressions.py .\表情素材 .\sd-staging
```

- 将 `sd-staging/expressions` 复制到 SD 卡根目录。彩蛋只从 `expressions/eggs/` 按需读取，普通动画轮播仍使用 `IPS/`。缺失或不合法的表情素材会跳过，继续使用其他可用画面。
- BOOT 常驻对话可以在确认或追问期间继续收音。B01、B02 只改变画面，B02 不会关闭 ESP32。C01 由一轮交互产生，程序不安排通知时间。E04 依赖对话内容来选择，程序不记录离开时长。

ESP32 驱动 A 组，BalanceLink 可随模型回复返回 B、C、E 组的一个文件 ID。语音回复期间优先显示说话动画，一次性情绪或彩蛋在播报后播放。收到回执的动作计划只说明控制链路成功接收，表情不能反映电机是否实际完成了动作。[设备协议](protocol.md)
