# Spoken prompts

The MP3 files here (the set-up prompts, and travel mode on and off) are compiled into a firmware that sets `voice_prompts: true` (see `scripts/build_voice.py`).
Their words are in `lines.json`.

They were made on 2026-12-05 (the two for travel mode on 2026-12-07) with Piper and its `en_US-ljspeech-medium` voice, which is trained on the LJ Speech
dataset (public domain). An earlier set from the `lessac` voice was replaced before any release: that voice's
dataset is licensed for research only.

To replace them with a recorded voice: put MP3 files of the same names here (mono, 16 kHz, about 24 kbit/s), run
`python3 scripts/build_voice.py`, and build.

How they were made: `echo "<the words>" | piper -m en_US-ljspeech-medium.onnx -f <name>.wav`, then
`ffmpeg -i <name>.wav -ac 1 -ar 16000 -b:a 24k <name>.mp3`.
