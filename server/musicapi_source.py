"""MusicAPI source adapter (search + audio fetch).

The community project at https://github.com/mohd-baquir-qureshi/music-api
documents two endpoints:

    GET /search?q=...&searchEngine=...
    GET /fetch?id=...

``/search`` returns ``id``/``title``/``img`` entries.  ``/fetch`` resolves an
id to a direct MP3 URL (or an HLS ``.m3u8`` playlist for the ``gaama``
engine).  The hosted deployment was deprecated in 2024 and currently answers
with Cloudflare error 1042, so ``MUSICAPI_BASE`` is configurable: point it at
a compatible deployment to use this source.

The phone cannot consume HLS or high-bitrate MP3 over EDGE, so this adapter
resolves the URL, downloads it, and (when ffmpeg is installed) transcodes to
the same 16/24/32 kbps mono MP3 profiles used by the local catalogue.
"""
from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import subprocess
import threading
import time
import unicodedata
import urllib.error
import urllib.parse
import urllib.request
from collections.abc import Callable
from pathlib import Path
from typing import Any

DEFAULT_BASE = "https://musicapi.x007.workers.dev"
BASE_URL = os.environ.get("MUSICAPI_BASE", DEFAULT_BASE).strip().rstrip("/")
ENGINE = os.environ.get("MUSICAPI_ENGINE", "seevn").strip().lower() or "seevn"
HOME_QUERY = os.environ.get("MUSICAPI_HOME_QUERY", "top hits").strip() or "top hits"

ENGINE_LABELS = {
    "gaama": "Gaana",
    "seevn": "JioSaavn",
    "hunjama": "Hungama",
    "mtmusic": "MTMusic",
    "wunk": "Wynk",
}
ENGINES = tuple(ENGINE_LABELS)
QUALITIES = (16, 24, 32)
PAGE_SIZE = 10
SEARCH_TTL_S = 300
MAX_JSON = 256 * 1024
MAX_AUDIO = 40 * 1024 * 1024
PHONE_BUFFER = 900 * 1024

_SEARCH_LOCK = threading.Lock()
_AUDIO_LOCK = threading.Lock()
_SEARCH_CACHE: dict[tuple[str, str], tuple[float, list[dict[str, Any]]]] = {}


class MusicApiError(RuntimeError):
    """Raised when the upstream service cannot satisfy a request."""


def _engine(name: str | None = None) -> str:
    value = (name or ENGINE).strip().lower()
    return value if value in ENGINE_LABELS else "seevn"


def engine_label(name: str | None = None) -> str:
    return ENGINE_LABELS.get(_engine(name), "MusicAPI")


def _ascii(text: Any, limit: int) -> str:
    """Keep the compact UI font and the device's ``|`` file format happy."""
    value = unicodedata.normalize("NFKD", str(text or ""))
    value = value.encode("ascii", "replace").decode("ascii")
    value = re.sub(r"[\x00-\x1f\x7f|]+", " ", value)
    value = " ".join(value.split())
    if len(value) > limit:
        value = value[: max(0, limit - 2)].rstrip() + ".."
    return value


def _short_id(engine: str, api_id: str) -> str:
    """24-byte client field: ``ma`` + 21 hex characters."""
    digest = hashlib.sha256(f"{engine}:{api_id}".encode("utf-8")).hexdigest()
    return "ma" + digest[:21]


def _get_json(path: str, params: dict[str, str] | None = None) -> dict[str, Any]:
    url = BASE_URL + path
    if params:
        url += "?" + urllib.parse.urlencode(params)
    request = urllib.request.Request(
        url,
        headers={
            "User-Agent": "SpotifyMRE/1.0 (musicapi)",
            "Accept": "application/json",
        },
    )
    try:
        with urllib.request.urlopen(request, timeout=20) as response:
            raw = response.read(MAX_JSON + 1)
    except urllib.error.HTTPError as exc:
        detail = ""
        try:
            detail = exc.read(160).decode("utf-8", "replace").strip()
        except Exception:
            pass
        message = f"MusicAPI HTTP {exc.code}"
        if detail:
            message += f": {detail}"
        raise MusicApiError(message) from exc
    except urllib.error.URLError as exc:
        raise MusicApiError(f"MusicAPI unreachable: {exc.reason}") from exc
    except TimeoutError as exc:
        raise MusicApiError("MusicAPI timeout") from exc
    if len(raw) > MAX_JSON:
        raise MusicApiError("MusicAPI response too large")
    try:
        payload = json.loads(raw.decode("utf-8", "replace"))
    except ValueError as exc:
        raise MusicApiError("MusicAPI returned invalid JSON") from exc
    if not isinstance(payload, dict):
        raise MusicApiError("MusicAPI returned an unexpected response")
    status = payload.get("status")
    if status not in (None, 200, "200"):
        message = payload.get("message") or f"status {status}"
        raise MusicApiError(f"MusicAPI error: {message}")
    return payload


def _raw_search(query: str, engine: str) -> list[dict[str, Any]]:
    payload = _get_json(
        "/search", {"q": query, "searchEngine": engine}
    )
    rows = payload.get("response")
    if isinstance(rows, dict):
        rows = [rows]
    if not isinstance(rows, list):
        raise MusicApiError("MusicAPI search returned no result list")
    return [row for row in rows if isinstance(row, dict)]


def _cached_search(query: str, engine: str) -> list[dict[str, Any]]:
    key = (engine, query.strip().lower())
    now = time.time()
    with _SEARCH_LOCK:
        hit = _SEARCH_CACHE.get(key)
    if hit and now - hit[0] < SEARCH_TTL_S:
        return hit[1]
    rows = _raw_search(query, engine)
    with _SEARCH_LOCK:
        if len(_SEARCH_CACHE) >= 64:
            oldest = min(_SEARCH_CACHE, key=lambda k: _SEARCH_CACHE[k][0])
            _SEARCH_CACHE.pop(oldest, None)
        _SEARCH_CACHE[key] = (now, rows)
    return rows


def _map_item(raw: dict[str, Any], engine: str) -> dict[str, Any] | None:
    api_id = str(raw.get("id") or "").strip()
    if not api_id:
        return None

    title = raw.get("title") or raw.get("song") or raw.get("name") or "Unknown"
    artist = raw.get("artist") or raw.get("singer") or raw.get("singers") or ""
    title = _ascii(title, 41)
    artist = _ascii(artist, 33)
    if not artist:
        # The documented response has no artist field; use the source name
        # rather than guessing from a "Song - Artist" title.
        artist = engine_label(engine)

    duration = raw.get("duration") or raw.get("duration_s") or 0
    try:
        duration_s = max(0, int(float(duration)))
    except (TypeError, ValueError):
        duration_s = 0

    return {
        "id": _short_id(engine, api_id),
        "api_id": api_id,
        "engine": engine,
        "title": title or "Unknown",
        "artist": artist,
        "duration_s": duration_s,
        "format": "mp3",
    }


def search(query: str, limit: int = PAGE_SIZE, offset: int = 0) -> list[dict[str, Any]]:
    """Return up to ``limit`` mapped tracks starting at ``offset``."""
    engine = _engine()
    text = (query or "").strip() or HOME_QUERY
    rows = _cached_search(text, engine)

    mapped: list[dict[str, Any]] = []
    seen: set[str] = set()
    for row in rows:
        item = _map_item(row, engine)
        if item and item["api_id"] not in seen:
            seen.add(item["api_id"])
            mapped.append(item)

    start = max(0, int(offset))
    end = start + max(1, int(limit))
    return mapped[start:end]


def fetch_url(api_id: str) -> str:
    """Resolve a search id to a direct audio URL (MP3 or HLS playlist)."""
    payload = _get_json("/fetch", {"id": api_id})
    value = payload.get("response")
    if isinstance(value, dict):
        value = value.get("url") or value.get("link") or value.get("stream")
    if not isinstance(value, str) or not value.startswith(("http://", "https://")):
        raise MusicApiError("MusicAPI did not return an audio URL")
    return value


def _download(url: str, destination: Path) -> str:
    request = urllib.request.Request(
        url,
        headers={
            "User-Agent": "SpotifyMRE/1.0 (musicapi)",
            "Accept": "audio/*,*/*;q=0.8",
        },
    )
    total = 0
    content_type = ""
    try:
        with urllib.request.urlopen(request, timeout=90) as response:
            content_type = response.headers.get("Content-Type", "")
            with destination.open("wb") as out:
                while True:
                    chunk = response.read(64 * 1024)
                    if not chunk:
                        break
                    total += len(chunk)
                    if total > MAX_AUDIO:
                        raise MusicApiError("MusicAPI audio too large")
                    out.write(chunk)
    except urllib.error.HTTPError as exc:
        raise MusicApiError(f"audio download HTTP {exc.code}") from exc
    except urllib.error.URLError as exc:
        raise MusicApiError(f"audio download failed: {exc.reason}") from exc
    except TimeoutError as exc:
        raise MusicApiError("audio download timeout") from exc
    if total == 0:
        destination.unlink(missing_ok=True)
        raise MusicApiError("audio download was empty")
    return content_type


def _ffmpeg() -> str | None:
    return shutil.which("ffmpeg")


def _looks_mp3(url: str, content_type: str) -> bool:
    path = urllib.parse.urlparse(url).path.lower()
    ctype = (content_type or "").lower()
    return path.endswith(".mp3") or "mpeg" in ctype or "mp3" in ctype


def _transcode(source: str, destination: Path, quality: int) -> bool:
    ffmpeg = _ffmpeg()
    if not ffmpeg:
        return False
    tmp = destination.with_name(destination.name + ".tmp")
    tmp.unlink(missing_ok=True)
    command = [
        ffmpeg,
        "-hide_banner",
        "-loglevel",
        "error",
        "-nostdin",
        "-y",
        "-user_agent",
        "SpotifyMRE/1.0 (musicapi)",
        "-i",
        source,
        "-vn",
        "-ac",
        "1",
        "-ar",
        "22050",
        "-codec:a",
        "libmp3lame",
        "-b:a",
        f"{quality}k",
        "-map_metadata",
        "-1",
        "-id3v2_version",
        "0",
        "-write_xing",
        "0",
        "-f",
        "mp3",
        str(tmp),
    ]
    try:
        result = subprocess.run(
            command,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            timeout=240,
        )
        if result.returncode != 0 or not tmp.exists() or tmp.stat().st_size == 0:
            tmp.unlink(missing_ok=True)
            return False
        os.replace(tmp, destination)
        return True
    except Exception:
        tmp.unlink(missing_ok=True)
        return False


def probe_duration(path: Path) -> int:
    ffprobe = shutil.which("ffprobe")
    if not ffprobe:
        return 0
    try:
        result = subprocess.run(
            [
                ffprobe,
                "-v",
                "error",
                "-show_entries",
                "format=duration",
                "-of",
                "default=nw=1:nk=1",
                str(path),
            ],
            capture_output=True,
            text=True,
            timeout=20,
        )
        return max(0, int(float(result.stdout.strip() or 0)))
    except Exception:
        return 0


def _is_hls(url: str) -> bool:
    path = urllib.parse.urlparse(url).path.lower()
    return path.endswith(".m3u8") or path.endswith(".m3u") or ".m3u8?" in url.lower()


def _build_audio(url: str, destination: Path, quality: int) -> None:
    if _is_hls(url):
        if not _ffmpeg():
            raise MusicApiError("HLS audio needs ffmpeg on the server")
        if not _transcode(url, destination, quality):
            raise MusicApiError("ffmpeg could not read the HLS stream")
        return

    source = destination.with_name(destination.name + ".src")
    source.unlink(missing_ok=True)
    try:
        content_type = _download(url, source)
        if _ffmpeg():
            if _transcode(str(source), destination, quality):
                return
            if not _looks_mp3(url, content_type):
                raise MusicApiError("ffmpeg could not decode the audio")
        if _looks_mp3(url, content_type):
            if source.stat().st_size > PHONE_BUFFER:
                raise MusicApiError(
                    "ffmpeg is required to fit this track in the phone buffer"
                )
            os.replace(source, destination)
            return
        raise MusicApiError(
            "this stream needs ffmpeg on the server (non-MP3 audio)"
        )
    finally:
        source.unlink(missing_ok=True)


def ensure_audio(
    track: dict[str, Any],
    quality: int,
    media_dir: Path,
    on_resolve: Callable[[str], None] | None = None,
) -> tuple[Path, int]:
    """Download/transcode a track once and return ``(cached_mp3, duration_s)``.

    ``track`` must contain the database fields ``id``, ``api_id`` and
    optionally ``stream_url``.  A fresh URL is resolved when the cached one
    expires or fails.  ``on_resolve`` receives newly resolved URLs so the
    caller can persist them.
    """
    if quality not in QUALITIES:
        quality = 24
    track_id = str(track["id"])
    cache_dir = Path(media_dir) / "musicapi"
    cache_dir.mkdir(parents=True, exist_ok=True)
    destination = cache_dir / f"{track_id}_{quality}.mp3"
    if destination.exists() and destination.stat().st_size > 0:
        return destination, probe_duration(destination)

    with _AUDIO_LOCK:
        if destination.exists() and destination.stat().st_size > 0:
            return destination, probe_duration(destination)

        candidates: list[str] = []
        cached = str(track.get("stream_url") or "")
        if cached.startswith(("http://", "https://")):
            candidates.append(cached)

        last_error: Exception | None = None
        for attempt in range(2):
            try:
                if attempt == 0 and candidates:
                    url = candidates[0]
                else:
                    url = fetch_url(str(track["api_id"]))
                    if url in candidates:
                        raise MusicApiError("MusicAPI returned the same URL")
                    if on_resolve:
                        try:
                            on_resolve(url)
                        except Exception:
                            pass
                _build_audio(url, destination, quality)
                return destination, probe_duration(destination)
            except MusicApiError as exc:
                last_error = exc
            except Exception as exc:  # network/disk errors become a 502
                last_error = MusicApiError(str(exc))
        raise MusicApiError(str(last_error or "audio unavailable"))
