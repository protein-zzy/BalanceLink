"""Convert named BalanceLink expression assets to the ESP32's ANM1 format."""

import argparse
import os
from pathlib import Path
import struct
import tempfile

from PIL import Image, ImageOps, ImageSequence


GROUPS = {
    "core": ("idle", "wake", "listen", "think", "speak", "busy", "success", "error"),
    "mood": ("bored", "sleep", "happy", "sorry"),
    "proactive": ("notify", "confirm", "followup"),
    "transition": ("blink",),
    "eggs": ("birthday", "newyear", "praise", "longtime"),
}
FOLDERS = {
    f"{'egg' if folder == 'eggs' else folder}_{state}_01": folder
    for folder, states in GROUPS.items()
    for state in states
}
SOURCE_EXTENSIONS = {".gif", ".webp", ".png"}
SIZE = 240


def convert(source, target):
    with Image.open(source) as image:
        frames = image.n_frames
        if not 1 <= frames <= 600:
            raise ValueError(f"{source.name}: expected 1–600 frames, found {frames}")

        target.parent.mkdir(parents=True, exist_ok=True)
        staging_path = None
        try:
            with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as output:
                staging_path = Path(output.name)
                output.write(struct.pack("<4I", 0x314D4E41, SIZE, SIZE, frames))
                duration = 0
                for frame in ImageSequence.Iterator(image):
                    delay = min(60000, max(10, int(frame.info.get("duration", 100) or 100)))
                    fitted = ImageOps.pad(frame.convert("RGBA"), (SIZE, SIZE),
                                          method=Image.Resampling.LANCZOS)
                    background = Image.new("RGBA", (SIZE, SIZE), "black")
                    background.alpha_composite(fitted)
                    rgb = background.convert("RGB").tobytes()
                    rgb332 = bytes((rgb[i] & 0xE0) | ((rgb[i + 1] & 0xE0) >> 3) | (rgb[i + 2] >> 6)
                                   for i in range(0, len(rgb), 3))
                    output.write(struct.pack("<I", delay))
                    output.write(rgb332)
                    duration += delay

            if source.stem.lower() == "transition_blink_01" and not 200 <= duration <= 300:
                raise ValueError(f"{source.name}: blink is {duration} ms, expected 200–300 ms")
            os.replace(staging_path, target)
        finally:
            if staging_path is not None:
                staging_path.unlink(missing_ok=True)
    return frames, duration


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="one named asset or a directory of named assets")
    parser.add_argument("output", type=Path, help="a staging directory representing the SD root")
    parser.add_argument("--replace", action="store_true", help="replace existing .anm files")
    args = parser.parse_args()
    if not args.source.exists():
        parser.error(f"source does not exist: {args.source}")

    sources = args.source.rglob("*") if args.source.is_dir() else (args.source,)
    assets = {}
    for source in sources:
        name = source.stem.lower()
        if not source.is_file() or source.suffix.lower() not in SOURCE_EXTENSIONS or name not in FOLDERS:
            continue
        if name in assets:
            parser.error(f"duplicate expression ID: {name}")
        assets[name] = source
    if not assets:
        parser.error("no named expression assets found")

    targets = {
        name: args.output / "expressions" / FOLDERS[name] / f"{name}.anm"
        for name in assets
    }
    if not args.replace:
        for target in targets.values():
            if target.exists():
                parser.error(f"output already exists: {target}; use --replace to update it")

    for name, source in sorted(assets.items()):
        try:
            frames, duration = convert(source, targets[name])
        except (OSError, ValueError) as error:
            parser.exit(1, f"{error}\n")
        print(f"{targets[name].relative_to(args.output)}: {frames} frame(s), {duration} ms")
    print(f"{len(assets)}/{len(FOLDERS)} expression asset(s) converted")


if __name__ == "__main__":
    main()
