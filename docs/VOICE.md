# Voice (optional, CPU-only)

Strata can listen and speak. Speech recognition and speech synthesis
run on the CPU, so the GPU stays free for the engine.

This is opt-in. Nothing changes unless you turn it on.

## Turn it on

You need two external programs and their models. They are not in this
repo, and no model weights are bundled:

- STT: `haas-gguf` with a Haas-ja-v1.5 GGUF model (q8_0 or q4_k).
- TTS: `irodori-cpu-say` with an Irodori-TTS GGUF model and a voice file.

```sh
STRATA_VOICE=1
STRATA_VOICE_HAAS_EXE=/path/to/haas-gguf
STRATA_VOICE_HAAS_MODEL=/path/to/haas-ja-v1.5-q8_0.gguf
STRATA_VOICE_TTS_CMD='irodori-cpu-say say model.gguf --voice voice.gguf --steps 4 --threads 12 --text {text} -o {out}'
```

Licenses and attribution: `notices/VOICE-NOTICE.md`.

## Use it

Server endpoints (OpenAI audio API shape), while `strata serve` runs
with the variables above:

- `POST /v1/audio/transcriptions` — multipart `file` (16 kHz WAV) or a
  raw WAV body. Returns `{"text": ...}`.
- `POST /v1/audio/speech` — JSON `{"input": "text"}`. Returns WAV audio,
  synthesized sentence by sentence.

With voice off, both answer 404 and the text API is unchanged.

Terminal, one voice turn against a running server:

```sh
strata voice question.wav --out-dir voice-out
```

## Measured numbers

Ryzen 5 4500, CPU only, 6.4 second Japanese test speech, median of 5
(measured in muse-voice-call on the same PC):

- STT (Haas-ja-v1.5 q8_0, resident): 0.60 s, exact transcript with
  punctuation.
- TTS (Irodori-TTS CPU): first sentence 1.73 s.

The LLM stage depends on the model you serve. Real-microphone and
noisy-speech accuracy are not measured yet.
