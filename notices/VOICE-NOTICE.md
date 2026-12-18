# NOTICE — voice multimodal module

No third-party code is copied into Strata by this module. STT/TTS run as
external subprocesses; model weights are never bundled and are downloaded
separately under their own licenses.

- Strata — MIT License (repo LICENSE).
- Haas-ja-v1.5 (third-intelligence/Haas-ja-v1.5) — Apache License 2.0.
  Quantized GGUF conversions (q8_0/q4_k) are derived works; keep the
  Apache-2.0 notice with any redistribution of the converted weights.
- speech.cpp (nyosegawa/speech.cpp) — MIT License. Used only as an
  external binary / worker protocol, not vendored. If vendored later,
  include its copyright and permission notice.
- Irodori-TTS models (dena-ai/Irodori-TTS-v5-Small-PDD-4step,
  Aratako/Irodori-TTS-v5-Small) — MIT License, plus ethical restrictions:
  no voice cloning/impersonation without explicit consent, no deepfakes
  or misleading synthetic speech. See zapabob/irodori-CPU-windows NOTICE.
- irodori-CPU-windows — Apache License 2.0 (port of nyosegawa/irodori-cpu).
- ggml — MIT License (already a Strata dependency).

Attribution must stay with any release that ships or downloads these
components; the app should show this notice on first voice enable.
