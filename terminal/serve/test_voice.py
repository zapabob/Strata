"""Voice multimodal module tests (mock external binaries, no GPU/downloads)."""
import io
import os
import sys
import wave

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))

from serve import voice  # noqa: E402


def _wav(seconds=0.1, rate=16000):
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate)
        w.writeframes(b"\x00\x00" * int(rate * seconds))
    return buf.getvalue()


def test_disabled_by_default(monkeypatch):
    monkeypatch.delenv("STRATA_VOICE", raising=False)
    assert voice.enabled() is False
    monkeypatch.setenv("STRATA_VOICE", "1")
    assert voice.enabled() is True


def test_split_sentences():
    assert voice.split_sentences("こんにちは。元気？はい！") == ["こんにちは。", "元気？", "はい！"]
    assert voice.split_sentences("") == []


def test_wav_pcm16k():
    assert len(voice.wav_pcm16k(_wav(0.5))) == 8000
    try:
        voice.wav_pcm16k(_wav(0.1, rate=8000))
        raise AssertionError("expected ValueError")
    except ValueError:
        pass


def test_transcribe_via_command(tmp_path):
    script = tmp_path / "stt.py"
    script.write_text("import sys; print('こんにちは、ボブニャン。')\n", encoding="utf-8")
    cfg = voice.VoiceConfig(stt_cmd=f'"{sys.executable}" "{script}"')
    text, dt = voice.transcribe(cfg, _wav())
    assert text == "こんにちは、ボブニャン。"
    assert dt >= 0


def test_synthesize_sentence_parts(tmp_path):
    script = tmp_path / "tts.py"
    script.write_text(
        "import sys, wave\n"
        "out = sys.argv[-1]\n"
        "w = wave.open(out, 'wb'); w.setnchannels(1); w.setsampwidth(2)\n"
        "w.setframerate(16000); w.writeframes(b'\\x00\\x00' * 1600); w.close()\n",
        encoding="utf-8")
    cfg = voice.VoiceConfig(tts_cmd=f'"{sys.executable}" "{script}" {{text}} {{out}}')
    parts, dt = voice.synthesize(cfg, "一文目。二文目。")
    assert len(parts) == 2
    assert all(p[:4] == b"RIFF" for p in parts)


def test_parse_multipart_file():
    wav = _wav()
    body = (b"--BOUNDARY\r\nContent-Disposition: form-data; name=\"file\"; "
            b"filename=\"a.wav\"\r\nContent-Type: audio/wav\r\n\r\n" + wav +
            b"\r\n--BOUNDARY--\r\n")
    got = voice.parse_multipart_file(body, "multipart/form-data; boundary=BOUNDARY")
    assert got == wav
