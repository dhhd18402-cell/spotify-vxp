"""Catalogue adapter for the Spotify-inspired MRE demo backend.

The built-in catalogue is deliberately tiny and uses only original,
synthesized demo audio.  A deployment can point SPOTIFY_CATALOGUE at a JSON
file with the same shape to supply a licensed/private catalogue instead.
"""
from __future__ import annotations

import json
import os
from pathlib import Path
from typing import Any

DEMO_TRACKS: list[dict[str, Any]] = [
    {
        "id": "demo01",
        "title": "Neon Skyline",
        "artist": "Aurora Circuit",
        "duration_s": 12,
        "source_file": "demo0.wav",
        "license": "Original synthesized demo loop (project-owned)",
        "source_url": "local:demo0",
    },
    {
        "id": "demo02",
        "title": "Midnight Drive",
        "artist": "Aurora Circuit",
        "duration_s": 12,
        "source_file": "demo1.wav",
        "license": "Original synthesized demo loop (project-owned)",
        "source_url": "local:demo1",
    },
    {
        "id": "demo03",
        "title": "Paper Planes",
        "artist": "Lo-Fi Labs",
        "duration_s": 12,
        "source_file": "demo2.wav",
        "license": "Original synthesized demo loop (project-owned)",
        "source_url": "local:demo2",
    },
    {
        "id": "demo04",
        "title": "Rainy Window",
        "artist": "Lo-Fi Labs",
        "duration_s": 12,
        "source_file": "demo3.wav",
        "license": "Original synthesized demo loop (project-owned)",
        "source_url": "local:demo3",
    },
    {
        "id": "demo05",
        "title": "Pixel Heart",
        "artist": "8-bit Brigade",
        "duration_s": 12,
        "source_file": "demo0.wav",
        "license": "Original synthesized demo loop (project-owned)",
        "source_url": "local:demo0",
    },
    {
        "id": "demo06",
        "title": "Static Bloom",
        "artist": "8-bit Brigade",
        "duration_s": 12,
        "source_file": "demo1.wav",
        "license": "Original synthesized demo loop (project-owned)",
        "source_url": "local:demo1",
    },
    {
        "id": "demo07",
        "title": "Golden Hour",
        "artist": "Sunset Relay",
        "duration_s": 12,
        "source_file": "demo2.wav",
        "license": "Original synthesized demo loop (project-owned)",
        "source_url": "local:demo2",
    },
    {
        "id": "demo08",
        "title": "Slow Motion",
        "artist": "Sunset Relay",
        "duration_s": 12,
        "source_file": "demo3.wav",
        "license": "Original synthesized demo loop (project-owned)",
        "source_url": "local:demo3",
    },
]

DEMO_PLAYLISTS: list[dict[str, Any]] = [
    {
        "id": "edge",
        "title": "EDGE Picks",
        "track_ids": ["demo01", "demo02", "demo07", "demo08"],
    },
    {
        "id": "night",
        "title": "Night Drive",
        "track_ids": ["demo03", "demo04", "demo05", "demo06"],
    },
    {
        "id": "chiptune",
        "title": "Chiptune",
        "track_ids": ["demo05", "demo06", "demo01", "demo02"],
    },
]

DEMO_FAVORITES = {"demo": ["demo01", "demo05"]}


def _load_json_catalogue(path: Path) -> tuple[list[dict[str, Any]], list[dict[str, Any]], dict[str, list[str]]]:
    with path.open("r", encoding="utf-8") as f:
        raw = json.load(f)
    tracks = raw.get("tracks", [])
    playlists = raw.get("playlists", [])
    favorites = raw.get("favorites", {})
    return tracks, playlists, favorites


def load_catalogue() -> tuple[list[dict[str, Any]], list[dict[str, Any]], dict[str, list[str]]]:
    override = os.environ.get("SPOTIFY_CATALOGUE", "").strip()
    if override:
        path = Path(override).expanduser()
        if not path.exists():
            raise FileNotFoundError(f"SPOTIFY_CATALOGUE does not exist: {path}")
        return _load_json_catalogue(path)
    return DEMO_TRACKS, DEMO_PLAYLISTS, DEMO_FAVORITES
