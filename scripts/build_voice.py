#!/usr/bin/env python3
"""Writes esphome/components/sd_cache/voice_clips.h from the MP3 files in esphome/components/sd_cache/voice/.

The clips are the spoken prompts: the set-up, and travel mode on and off (their words are in voice/lines.json). They are compiled into a firmware
only where `voice_prompts: true` is set for the sd_cache source, and played as hatch-voice://<name>.

  python3 scripts/build_voice.py            writes voice_clips.h
  python3 scripts/build_voice.py --check    exits 1 when voice_clips.h is not what the MP3 files give
"""
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parents[1] / "esphome/components/sd_cache"


def header() -> str:
    out = ["// Made by scripts/build_voice.py from voice/*.mp3. Do not edit.", "#pragma once", "#include <cstddef>", "#include <cstdint>",
           "namespace esphome::sd_cache {"]
    names = []
    for f in sorted((HERE / "voice").glob("*.mp3")):
        data = f.read_bytes()
        names.append((f.stem, len(data)))
        out.append(f"static const uint8_t VOICE_{f.stem.upper()}[] = {{")
        out += ["  " + ",".join(str(b) for b in data[i:i + 32]) + "," for i in range(0, len(data), 32)]
        out.append("};")
    out.append("struct VoiceClip { const char *name; const uint8_t *data; size_t size; };")
    out.append("static const VoiceClip VOICE_CLIPS[] = {")
    out += [f'  {{"{n}", VOICE_{n.upper()}, {size}}},' for n, size in names]
    out += ["};", "}  // namespace esphome::sd_cache", ""]
    return "\n".join(out)


if __name__ == "__main__":
    target = HERE / "voice_clips.h"
    text = header()
    if "--check" in sys.argv:
        sys.exit(0 if target.exists() and target.read_text() == text else 1)
    target.write_text(text)
    print(f"voice_clips.h: {len(text)} characters")
