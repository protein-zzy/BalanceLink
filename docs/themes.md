# BalanceLink 主题包规范 v1

简体中文 · [English](themes.en.md)

主题包扩展名为 `.cltheme`，内部是普通 ZIP。主题可以在 BalanceLink 的「外观」页面编辑、另存和导出。手动编辑时可将它作为 ZIP 解压，修改清单或替换素材，再将以下文件直接压缩到 ZIP 根目录，并改回 `.cltheme`。

| 文件 | 内容 |
|---|---|
| `theme.json` | 必需的 UTF‑8 清单，最多 8 KiB |
| `background.png`、`background.jpg` 或 `background.jpeg` | 可选背景图，两边均最多 4096 像素，最多 12 MiB |
| `music.mp3` 或 `music.wav` | 可选电脑端循环音乐，最多 25 MiB，编码需可由 Windows 解码 |

清单字段示例。

```json
{
  "Version": 1,
  "Name": "潮汐蓝",
  "Canvas": "#111D2C",
  "Panel": "#1A293B",
  "Text": "#EAF4FF",
  "Sidebar": "#0D1725",
  "Accent": "#67C8DF",
  "Background": "background.png",
  "BackgroundOpacity": 0.32,
  "Music": "music.wav",
  "MusicVolume": 0.18
}
```

- 五个颜色字段使用六位 `#RRGGBB`，正文对底色和面板的对比度至少为 4.5:1。按钮文字、边框、侧栏文字由程序根据配色计算。
- 省略某项素材时可写 `null`。压缩包中仅保留清单实际引用的素材。背景强度为 `0–0.4`，音乐音量为 `0–1`。
- 主题包只支持静态颜色、背景图和音频。包含目录、脚本、重复文件或未知文件的包会被拒绝。
- 保存的自定义主题位于程序同目录的 `theme-library`，上次使用的主题和播放开关保存在 `appearance.local.json`。迁移一套主题时直接分享 `.cltheme`，迁移整个主题库时复制这两个项目。
- 导入的主题可以修改后覆盖，或用「另存为新主题」保留多个版本。导出包只包含该主题的清单与素材。模型、设备令牌、记录和音乐播放开关保存在包之外。
