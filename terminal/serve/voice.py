#!/usr/bin/env python3
"""Optional voice multimodal module for the Strata server (CPU-only).

Audio in -> Haas-ja STT (external CPU binary, kept resident) -> Strata
LLM (existing /v1/chat/completions) -> Irodori TTS (external CPU
binary, sentence by sentence) -> audio out.

Design / license boundary:
- No third-party code is copied and no model weights are bundled.
  STT/TTS run as external subprocesses behind documented protocols;
  each keeps its own license (see notices/VOICE-NOTICE.md).
- Feature-flagged: nothing runs unless STRATA_VOICE=1. With the flag
  off the audio endpoints answer 404 and the text path is untouched.
- CPU-only by construction: the resident STT is started with
  ``--backend cpu``; TTS is irodori-cpu. The GPU stays free for the
  Strata engine / local AI.

Config (environment):
  STRATA_VOICE=1
  STRATA_VOICE_HAAS_EXE   haas-gguf executable (resident STT)
  STRATA_VOICE_HAAS_MODEL Haas-ja-v1.5 GGUF (q8_0/q4_k, separate download)
  STRATA_VOICE_HAAS_THREADS  default 12
  STRATA_VOICE_STT_CMD    alternative one-shot STT command ({wav} placeholder)
  STRATA_VOICE_TTS_CMD    TTS command template with {text} and {out}
"""
from __future__ import annotations

import array
import json
import os
import queue
import re
import struct
import subprocess
import tempfile
import threading
import time
import wave
from dataclasses import dataclass, field
from pathlib import Path


def enabled() -> bool:
    return os.environ.get("STRATA_VOICE", "0") == "1"


@dataclass
class VoiceConfig:
    haas_exe: str = field(default_factory=lambda: os.environ.get("STRATA_VOICE_HAAS_EXE", ""))
    haas_model: str = field(default_factory=lambda: os.environ.get("STRATA_VOICE_HAAS_MODEL", ""))
    haas_threads: str = field(default_factory=lambda: os.environ.get("STRATA_VOICE_HAAS_THREADS", "12"))
    stt_cmd: str = field(default_factory=lambda: os.environ.get("STRATA_VOICE_STT_CMD", ""))
    tts_cmd: str = field(default_factory=lambda: os.environ.get("STRATA_VOICE_TTS_CMD", ""))


def split_sentences(text: str) -> list[str]:
    return [p for p in re.split(r"(?<=[。！？!?])\s*", text.strip()) if p]


def wav_pcm16k(data: bytes) -> list[float]:
    """Decode a 16 kHz WAV (16-bit PCM or float32, any channel count)."""
    import io
    with wave.open(io.BytesIO(data), "rb") as w:
        ch, sw, rate, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    if rate != 16000:
        raise ValueError(f"expected 16kHz wav, got {rate}")
    if sw == 2:
        a = array.array("h"); a.frombytes(raw[:len(raw) // 2 * 2])
        vals = [x / 32768.0 for x in a]
    elif sw == 4:
        a = array.array("f"); a.frombytes(raw[:len(raw) // 4 * 4])
        vals = list(a)
    else:
        raise ValueError(f"unsupported sample width {sw}")
    if ch > 1:
        vals = [sum(vals[i:i + ch]) / ch for i in range(0, len(vals) - ch + 1, ch)]
    return vals


class ResidentHaas:
    """haas-gguf --live-stdin --method draft kept resident (CPU only).

    Ported from muse-voice-call server.py: feed float32 PCM frames,
    trailing silence commits the phrase, committed-text diff is the
    transcript. Recycles after 50 utterances / 4000 committed chars.
    """

    def __init__(self, cfg: VoiceConfig):
        self.cfg = cfg
        self.proc = None
        self.lines: queue.Queue | None = None
        self.committed = ""
        self.count = 0
        self.lock = threading.Lock()

    def _reader(self, proc, q):
        try:
            for raw in proc.stdout:
                q.put(raw.decode("utf-8", "replace").rstrip("\r\n"))
        except Exception:
            pass
        q.put(None)

    def stop(self):
        if self.proc:
            try:
                self.proc.kill()
            except Exception:
                pass
        self.proc = None
        self.committed = ""
        self.count = 0

    def ensure(self) -> bool:
        if self.proc and self.proc.poll() is None:
            return True
        if not self.cfg.haas_exe or not Path(self.cfg.haas_exe).exists():
            return False
        if not self.cfg.haas_model or not Path(self.cfg.haas_model).exists():
            return False
        try:
            self.proc = subprocess.Popen(
                [self.cfg.haas_exe, "-m", self.cfg.haas_model,
                 "--backend", "cpu", "-t", self.cfg.haas_threads,
                 "--live-stdin", "--method", "draft", "--pause", "0.6"],
                stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL)
            self.lines = queue.Queue()
            threading.Thread(target=self._reader, args=(self.proc, self.lines),
                             daemon=True).start()
            deadline = time.time() + 180
            while time.time() < deadline:
                line = self.lines.get(timeout=max(1, deadline - time.time()))
                if line is None:
                    break
                if line == "READY":
                    return True
        except Exception:
            pass
        self.stop()
        return False

    def transcribe_wav(self, data: bytes) -> str:
        pcm = wav_pcm16k(data)
        with self.lock:
            for attempt in range(2):
                if not self.ensure():
                    raise RuntimeError("haas STT unavailable (check STRATA_VOICE_HAAS_EXE/MODEL)")
                try:
                    frames = pcm + [0.0] * int(16000 * 0.8)
                    self.proc.stdin.write(struct.pack("<I", len(frames)))
                    self.proc.stdin.write(struct.pack("<%df" % len(frames), *frames))
                    self.proc.stdin.flush()
                    deadline = time.time() + 90
                    while time.time() < deadline:
                        line = self.lines.get(timeout=max(1, deadline - time.time()))
                        if line is None:
                            raise RuntimeError("haas exited")
                        if "\t" not in line:
                            continue
                        committed = line.split("\t", 1)[0]
                        if committed == self.committed:
                            continue
                        text = (committed[len(self.committed):]
                                if committed.startswith(self.committed) else committed)
                        self.committed = committed
                        self.count += 1
                        if self.count >= 50 or len(self.committed) > 4000:
                            self.stop()
                        return text.strip()
                    raise RuntimeError("haas timeout")
                except Exception:
                    self.stop()
                    if attempt == 1:
                        raise
        raise RuntimeError("haas failed")


_resident: ResidentHaas | None = None
_resident_lock = threading.Lock()


def resident(cfg: VoiceConfig) -> ResidentHaas:
    global _resident
    with _resident_lock:
        if _resident is None:
            _resident = ResidentHaas(cfg)
        return _resident


def transcribe(cfg: VoiceConfig, wav_data: bytes) -> tuple[str, float]:
    t0 = time.perf_counter()
    if cfg.haas_exe:
        text = resident(cfg).transcribe_wav(wav_data)
    elif cfg.stt_cmd:
        with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as f:
            f.write(wav_data)
            path = f.name
        try:
            tmpl = cfg.stt_cmd if "{wav}" in cfg.stt_cmd else cfg.stt_cmd + " {wav}"
            r = subprocess.run(tmpl.format(wav=path), shell=True, capture_output=True,
                               text=True, encoding="utf-8", errors="replace", timeout=180)
            if r.returncode != 0:
                raise RuntimeError(f"STT command failed ({r.returncode}): {r.stderr[-500:]}")
            text = r.stdout.strip()
        finally:
            os.unlink(path)
    else:
        raise RuntimeError("no STT configured (STRATA_VOICE_HAAS_EXE or STRATA_VOICE_STT_CMD)")
    return text, time.perf_counter() - t0


def synthesize(cfg: VoiceConfig, text: str) -> tuple[list[bytes], float]:
    """Sentence-split TTS; returns WAV parts in order."""
    if not cfg.tts_cmd:
        raise RuntimeError("no TTS configured (STRATA_VOICE_TTS_CMD)")
    t0 = time.perf_counter()
    parts = []
    with tempfile.TemporaryDirectory() as td:
        for i, sent in enumerate(split_sentences(text)):
            out = Path(td) / f"reply-{i}.wav"
            cmd = cfg.tts_cmd.format(text=json.dumps(sent, ensure_ascii=False), out=str(out))
            r = subprocess.run(cmd, shell=True, capture_output=True, text=True,
                               encoding="utf-8", errors="replace", timeout=180)
            if r.returncode != 0 or not out.exists():
                raise RuntimeError(f"TTS command failed ({r.returncode}): {r.stderr[-500:]}")
            parts.append(out.read_bytes())
    return parts, time.perf_counter() - t0


def parse_multipart_file(body: bytes, content_type: str) -> bytes | None:
    """Extract the `file` part from an OpenAI-style multipart upload."""
    m = re.search(r"boundary=([^;]+)", content_type or "")
    if not m:
        return None
    boundary = m.group(1).strip().strip('"').encode()
    for part in body.split(b"--" + boundary):
        if b'name="file"' not in part:
            continue
        head, sep, data = part.partition(b"\r\n\r\n")
        if not sep:
            continue
        return data.rstrip(b"\r\n")
    return None
