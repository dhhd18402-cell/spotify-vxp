"""Generate the original demo loops used by the local catalogue.

The loops are synthesized from scratch (no third-party recordings) and are
written as 8 kHz, 8-bit mono WAV files.  They are intentionally short and
small so the server can be started without shipping large media files.
"""
from __future__ import annotations

import math
import os
import random
import struct
from pathlib import Path

SR = 8000
DUR = 12.0
N = int(SR * DUR)


def _note(freq: float, t: float, kind: int = 0, vol: float = 1.0) -> float:
    x = 2 * math.pi * freq * t
    if kind == 0:
        v = math.sin(x)
    elif kind == 1:
        v = 1.0 if math.sin(x) >= 0 else -1.0
    elif kind == 2:
        v = (2 / math.pi) * math.asin(math.sin(x))
    else:
        v = math.sin(x) + 0.5 * math.sin(2 * x) + 0.25 * math.sin(3 * x)
    return v * vol


def _env(t: float, dur: float, attack: float = 0.01, release: float = 0.08) -> float:
    if t < attack:
        return t / attack
    if t > dur - release:
        return max(0.0, (dur - t) / release)
    return 1.0


def _midi(n: int) -> float:
    return 440.0 * (2.0 ** ((n - 69) / 12.0))


def make_loop(style: int) -> bytes:
    rng = random.Random(7 + style)
    buf = [0.0] * N
    chords = [
        [57, 60, 64],
        [53, 57, 60],
        [48, 52, 55],
        [55, 59, 62],
    ]
    if style == 0:
        prog, bpm, div = [0, 1, 2, 3], 112, 4
    elif style == 1:
        prog, bpm, div = [1, 0, 3, 2], 96, 2
    elif style == 2:
        prog, bpm, div = [0, 2, 1, 3], 76, 1
    else:
        prog, bpm, div = [0, 1, 2, 3], 132, 4
    beat = 60.0 / bpm
    step = beat / div
    steps = int(DUR / step)

    for s in range(steps):
        t0 = s * step
        ch = chords[prog[(s // (div * 2)) % 4]]
        if s % div == 0:
            f = _midi(ch[0] - 12)
            dur = beat * 0.9
            for i in range(int(dur * SR)):
                t = t0 + i / SR
                if t >= DUR:
                    break
                v = _note(f, t, 1 if style == 3 else 0, 0.18)
                buf[int(t * SR)] += v * _env(i / SR, dur, 0.005, 0.12)
        if style != 2 or s % 2 == 0:
            n = ch[s % len(ch)] + (12 if (style == 0 and s % 8 >= 4) else 0)
            f = _midi(n)
            dur = step * 0.9
            for i in range(int(dur * SR)):
                t = t0 + i / SR
                if t >= DUR:
                    break
                kind = 3 if style == 0 else (1 if style == 3 else 2)
                v = _note(f, t, kind, 0.10)
                buf[int(t * SR)] += v * _env(i / SR, dur, 0.005, 0.06)
        if s % 2 == 0:
            mel = [0, 3, 7, 5, 3, 7, 10, 7, 0, 3, 5, 7, 5, 3, 2, 0]
            n = chords[prog[(s // (div * 2)) % 4]][0] + 12 + mel[(s // 2) % len(mel)]
            f = _midi(n)
            dur = step * 1.8
            for i in range(int(dur * SR)):
                t = t0 + i / SR
                if t >= DUR:
                    break
                kind = 1 if style == 3 else 0
                v = _note(f, t, kind, 0.075)
                buf[int(t * SR)] += v * _env(i / SR, dur, 0.01, 0.10)
        if s % div == 0:
            for i in range(int(0.08 * SR)):
                t = t0 + i / SR
                if t >= DUR:
                    break
                v = (rng.random() * 2 - 1) * math.exp(-i / (0.025 * SR)) * 0.10
                buf[int(t * SR)] += v
        if style != 2 and s % div == div // 2:
            for i in range(int(0.05 * SR)):
                t = t0 + i / SR
                if t >= DUR:
                    break
                v = (rng.random() * 2 - 1) * math.exp(-i / (0.012 * SR)) * 0.07
                buf[int(t * SR)] += v

    pcm = bytearray()
    for v in buf:
        if style == 2:
            v += (rng.random() * 2 - 1) * 0.012
        v = max(-1.0, min(1.0, v))
        pcm.append(int(128 + v * 110))
    return _wav(bytes(pcm))


def _wav(pcm: bytes) -> bytes:
    hdr = b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt "
    hdr += struct.pack("<IHHIIHH", 16, 1, 1, SR, SR, 1, 8)
    hdr += b"data" + struct.pack("<I", len(pcm))
    return hdr + pcm


def ensure_demo_wavs(media_dir: Path) -> list[Path]:
    """Create demo0.wav..demo3.wav if they are missing or truncated."""
    media_dir.mkdir(parents=True, exist_ok=True)
    paths: list[Path] = []
    for style in range(4):
        path = media_dir / f"demo{style}.wav"
        expected = 44 + N
        if not path.exists() or path.stat().st_size != expected:
            tmp = path.with_suffix(".tmp")
            tmp.write_bytes(make_loop(style))
            os.replace(tmp, path)
        paths.append(path)
    return paths
