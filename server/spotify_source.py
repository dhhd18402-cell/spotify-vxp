"""Spotify Web API source adapter (search + 30-second preview only).

The Spotify Web API never returns full-length audio.  It returns a single
``preview_url`` (a ~30 s MP3 on Spotify's CDN) for tracks that still have a
preview available.  Full playback needs the Spotify SDK + Premium and cannot
run on an MRE VXP, so this adapter is strictly preview-only.

Credentials come from the environment:

    SPOTIFY_CLIENT_ID
    SPOTIFY_CLIENT_SECRET

Uses only the Python standard library (urllib) so no extra dependency is
required.  Client-credentials flow is cached until shortly before expiry.
"""
from __future__ import annotations

import json
import os
import time
import urllib.parse
import urllib.request
from typing import Any

TOKEN_URL = "https://accounts.spotify.com/api/token"
SEARCH_URL = "https://api.spotify.com/v1/search"
PREVIEW_SECONDS = 30

_token_cache: dict[str, Any] = {"value": "", "expiry": 0.0}


def is_configured() -> bool:
    return bool(os.environ.get("SPOTIFY_CLIENT_ID", "").strip()) and bool(
        os.environ.get("SPOTIFY_CLIENT_SECRET", "").strip()
    )


def _post_form(url: str, data: dict[str, str]) -> dict[str, Any]:
    body = urllib.parse.urlencode(data).encode("utf-8")
    req = urllib.request.Request(url, data=body, method="POST")
    req.add_header("Content-Type", "application/x-www-form-urlencoded")
    with urllib.request.urlopen(req, timeout=20) as resp:
        return json.loads(resp.read().decode("utf-8"))


def _get_json(url: str, token: str) -> dict[str, Any]:
    req = urllib.request.Request(url, method="GET")
    req.add_header("Authorization", f"Bearer {token}")
    with urllib.request.urlopen(req, timeout=20) as resp:
        return json.loads(resp.read().decode("utf-8"))


def get_token() -> str:
    now = time.time()
    if _token_cache["value"] and now < _token_cache["expiry"]:
        return _token_cache["value"]
    cid = os.environ.get("SPOTIFY_CLIENT_ID", "").strip()
    secret = os.environ.get("SPOTIFY_CLIENT_SECRET", "").strip()
    if not cid or not secret:
        raise RuntimeError("SPOTIFY_CLIENT_ID / SPOTIFY_CLIENT_SECRET not set")
    import base64

    basic = base64.b64encode(f"{cid}:{secret}".encode("utf-8")).decode("ascii")
    body = urllib.parse.urlencode({"grant_type": "client_credentials"}).encode()
    req = urllib.request.Request(TOKEN_URL, data=body, method="POST")
    req.add_header("Authorization", f"Basic {basic}")
    req.add_header("Content-Type", "application/x-www-form-urlencoded")
    with urllib.request.urlopen(req, timeout=20) as resp:
        payload = json.loads(resp.read().decode("utf-8"))
    token = payload["access_token"]
    expires_in = int(payload.get("expires_in", 3600))
    _token_cache["value"] = token
    _token_cache["expiry"] = now + max(60, expires_in - 60)
    return token


def _map_track(obj: dict[str, Any]) -> dict[str, Any] | None:
    preview = obj.get("preview_url")
    if not preview:
        return None
    artists = ", ".join(a.get("name", "") for a in obj.get("artists", []))
    return {
        "id": f"spotify:{obj['id']}",
        "title": obj.get("name", ""),
        "artist": artists,
        "duration_s": PREVIEW_SECONDS,
        "format": "mp3",
        "license": "Spotify 30s preview (subject to Spotify ToS)",
        "source_url": preview,
        "preview_url": preview,
    }


def search(query: str, limit: int = 10, offset: int = 0) -> list[dict[str, Any]]:
    token = get_token()
    params = urllib.parse.urlencode(
        {"q": query, "type": "track", "limit": limit, "offset": offset}
    )
    data = _get_json(f"{SEARCH_URL}?{params}", token)
    items = data.get("tracks", {}).get("items", [])
    out: list[dict[str, Any]] = []
    for obj in items:
        mapped = _map_track(obj)
        if mapped:
            out.append(mapped)
    return out


def preview_url(track_id: str) -> str | None:
    """Resolve a preview URL for an id of the form ``spotify:<spotifyId>``."""
    if not track_id.startswith("spotify:"):
        return None
    real = track_id.split(":", 1)[1]
    token = get_token()
    data = _get_json(f"https://api.spotify.com/v1/tracks/{real}", token)
    return data.get("preview_url")


def fetch_preview_bytes(url: str, max_bytes: int = 2 * 1024 * 1024) -> bytes:
    req = urllib.request.Request(url, method="GET")
    with urllib.request.urlopen(req, timeout=60) as resp:
        return resp.read(max_bytes)