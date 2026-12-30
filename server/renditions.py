"""Low-bitrate mono MP3 rendition generation.

Pre-encoding is intentionally done on the server, never on the phone.  The
preferred encoder is lameenc (a small Python wheel); ffmpeg is used when it is
already installed.  If neither is available the backend serves the original
8 kHz WAV so the demo still works, and reports ``format: "wav"`` in JSON.
"""
from __future__ import annotations

import math
import os
import shutil
import struct
import subprocess
import wave
from pathlib import Path

QUALITIES = (16, 24, 32)
TARGET_RATE = 22050


def _read_mono_pcm(path: Path) -> tuple[list[float], int]:
    with wave.open(str(path), "rb") as w:
        channels = w.getnchannels()
        width = w.getsampwidth()
        rate = w.getframerate()
        raw = w.readframes(w.getnframes())
    samples: list[float] = []
    if width == 1:
        for i in range(0, len(raw), channels):
            total = 0
            for c in range(channels):
                total += raw[i + c] - 128
            samples.append(total / channels / 128.0)
    elif width == 2:
        step = 2 * channels
        for i in range(0, len(raw), step):
            total = 0
            for c in range(channels):
                total += struct.unpack_from("<h", raw, i + 2 * c)[0]
            samples.append(total / channels / 32768.0)
    elif width == 3:
        step = 3 * channels
        for i in range(0, len(raw), step):
            total = 0
            for c in range(channels):
                v = int.from_bytes(raw[i + 3 * c:i + 3 * c + 3], "little", signed=True)
                total += v
            samples.append(total / channels / 8388608.0)
    else:
        raise ValueError(f"unsupported WAV sample width: {width}")
    return samples, rate


def _resample(samples: list[float], rate: int, target: int) -> list[float]:
    if rate == target or not samples:
        return samples
    out_len = max(1, int(len(samples) * target / rate))
    out: list[float] = []
    ratio = rate / target
    for i in range(out_len):
        pos = i * ratio
        j = int(pos)
        if j >= len(samples) - 1:
            out.append(samples[-1])
            continue
        frac = pos - j
        out.append(samples[j] * (1.0 - frac) + samples[j + 1] * frac)
    return out


def _pcm16(samples: list[float]) -> bytes:
    data = bytearray()
    for v in samples:
        if v > 1.0:
            v = 1.0
        elif v < -1.0:
            v = -1.0
        data += struct.pack("<h", int(v * 32767))
    return bytes(data)


def _encode_lameenc(source: Path, out: Path, quality: int) -> bool:
    try:
        import lameenc  # type: ignore
    except Exception:
        return False
    try:
        samples, rate = _read_mono_pcm(source)
        samples = _resample(samples, rate, TARGET_RATE)
        enc = lameenc.Encoder()
        enc.set_bit_rate(quality)
        enc.set_in_sample_rate(TARGET_RATE)
        enc.set_channels(1)
        enc.set_quality(5)
        payload = enc.encode(_pcm16(samples)) + enc.flush()
        if not payload:
            return False
        tmp = out.with_suffix(".tmp")
        tmp.write_bytes(payload)
        os.replace(tmp, out)
        return True
    except Exception:
        return False


def _encode_ffmpeg(source: Path, out: Path, quality: int) -> bool:
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        return False
    tmp = out.with_suffix(".tmp")
    cmd = [
        ffmpeg, "-hide_banner", "-loglevel", "error", "-y",
        "-i", str(source), "-vn", "-ac", "1", "-ar", str(TARGET_RATE),
        "-codec:a", "libmp3lame", "-b:a", f"{quality}k",
        "-map_metadata", "-1", "-id3v2_version", "0", "-write_xing", "0",
        str(tmp),
    ]
    try:
        result = subprocess.run(cmd, stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL, timeout=60)
        if result.returncode != 0 or not tmp.exists() or tmp.stat().st_size == 0:
            tmp.unlink(missing_ok=True)
            return False
        os.replace(tmp, out)
        return True
    except Exception:
        tmp.unlink(missing_ok=True)
        return False


def ensure_renditions(media_dir: Path, tracks: list[dict]) -> None:
    """Create the three requested MP3 variants for every catalogue track."""
    out_dir = media_dir / "renditions"
    out_dir.mkdir(parents=True, exist_ok=True)
    for track in tracks:
        source = media_dir / str(track.get("source_file", ""))
        if not source.exists():
            continue
        for quality in QUALITIES:
            out = out_dir / f"{track['id']}_{quality}.mp3"
            if out.exists() and out.stat().st_size > 0:
                continue
            ok = _encode_lameenc(source, out, quality)
            if not ok:
                ok = _encode_ffmpeg(source, out, quality)
            if not ok:
                break


def format_for(media_dir: Path, track_id: str) -> str:
    """Return the wire format for a track, keeping JSON and stream in sync."""
    out_dir = media_dir / "renditions"
    for quality in QUALITIES:
        path = out_dir / f"{track_id}_{quality}.mp3"
        if not path.exists() or path.stat().st_size == 0:
            return "wav"
    return "mp3"


def path_for(media_dir: Path, track_id: str, quality: int, source_file: str) -> tuple[Path, str]:
    """Return (file, format) for a requested quality."""
    fmt = format_for(media_dir, track_id)
    if fmt == "mp3":
        path = media_dir / "renditions" / f"{track_id}_{quality}.mp3"
        if path.exists() and path.stat().st_size > 0:
            return path, "mp3"
    return media_dir / source_file, "wav"


def media_type(fmt: str) -> str:
    return "audio/mpeg" if fmt == "mp3" else "audio/wav"
