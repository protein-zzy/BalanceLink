# BalanceLink Theme Pack Specification v1

[简体中文](themes.md) · English

A `.cltheme` file is a standard ZIP archive. Use **Appearance** in BalanceLink to edit, save, or export themes. To edit a pack manually, unpack it as a ZIP, modify the manifest or replace the assets, then put the files directly in the root of a new archive and change its extension to `.cltheme`.

| File | Purpose |
|---|---|
| `theme.json` | Required UTF-8 manifest, up to 8 KiB |
| `background.png`, `background.jpg`, or `background.jpeg` | Optional background image, up to 4096 pixels on either side and 12 MiB |
| `music.mp3` or `music.wav` | Optional looping music for the PC, up to 25 MiB. The encoding must be supported by Windows |

An example manifest follows.

```json
{
  "Version": 1,
  "Name": "Tidal Blue",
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

- Use six-digit `#RRGGBB` values for the five color fields. The text color needs at least 4.5:1 contrast against both the canvas and the panel. BalanceLink derives button text, borders, and sidebar text from the palette.
- Set a missing media field to `null`. Keep only the files referenced in the manifest. Background opacity ranges from `0` to `0.4`. Music volume ranges from `0` to `1`.
- Packs support static colors, images, and audio. BalanceLink rejects archives containing directories, scripts, duplicate files, or unknown entries.
- Custom themes are stored in `theme-library` beside the program. The last selected theme and playback toggle are stored in `appearance.local.json`. Share a single `.cltheme` to move one theme, or copy both items to move the whole local theme library.
- Update imported themes in place after saving them, or use **Save as new theme** to keep multiple versions. An exported pack contains the selected theme's manifest and assets. Model settings, device tokens, logs, and the music playback toggle stay in local application data.
