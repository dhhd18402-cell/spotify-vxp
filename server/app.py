"""FastAPI backend for the Spotify-inspired MRE music client.

Endpoints (compact JSON, EDGE-friendly):

    GET /v1/home                         Home sections + first page of tracks
    GET /v1/search?q=QUERY&page=0        Up to 10 results per page
    GET /v1/track/{id}                   Title, artist, duration, qualities
    GET /v1/stream/{id}?quality=24       Audio response (progressive)
    GET /v1/playlist/{id}?page=0         Paginated playlist contents
    GET /v1/library/favorites?device=..  Favorites list
    POST /v1/library/favorites           Add a favorite
    DELETE /v1/library/favorites/{id}    Remove a favorite
    GET /v1/health                       Liveness probe

The catalogue is deliberately tiny and uses only original, synthesized demo
audio.  Point SPOTIFY_CATALOGUE at a JSON file to supply a licensed/private
catalogue instead.  Audio is pre-encoded on the server; the phone never
transcodes.
"""
from __future__ import annotations

import os
from pathlib import Path

from fastapi import FastAPI, HTTPException, Query
from fastapi.responses import FileResponse, JSONResponse, Response

import catalogue
import database
import demo_audio
import musicapi_source
import renditions
import spotify_source
from models import (
    FavoriteRequest,
    ItemsResponse,
    OkResponse,
    TrackResponse,
)

BASE_DIR = Path(__file__).resolve().parent
MEDIA_DIR = Path(os.environ.get("SPOTIFY_MEDIA", str(BASE_DIR / "media")))

# "local" (default) uses the bundled demo catalogue; "spotify" uses the
# Spotify Web API (30 s previews only) when credentials are configured;
# "musicapi" uses the community MusicAPI search/fetch service.
SOURCE = os.environ.get("SPOTIFY_SOURCE", "local").strip().lower()
SPOTIFY_LIMIT = 10

app = FastAPI(title="Spotify MRE Backend", version=2)


def _use_spotify() -> bool:
    return SOURCE == "spotify" and spotify_source.is_configured()


def _use_musicapi() -> bool:
    return SOURCE == "musicapi"


def _remember_musicapi(items: list[dict]) -> None:
    for item in items:
        database.upsert_musicapi_track(item)


def _public(item: dict) -> dict:
    return {
        "id": item["id"],
        "title": item["title"],
        "artist": item["artist"],
        "duration_s": int(item.get("duration_s", 0)),
        "format": item.get("format", "mp3"),
    }


def _stream_musicapi(item: dict, quality: int) -> FileResponse:
    try:
        path, duration = musicapi_source.ensure_audio(
            item,
            quality,
            MEDIA_DIR,
            on_resolve=lambda url: database.set_musicapi_stream(item["id"], url),
        )
    except musicapi_source.MusicApiError as exc:
        raise HTTPException(status_code=502, detail=str(exc)[:200]) from exc
    if duration:
        database.set_musicapi_duration(item["id"], duration)
    return FileResponse(str(path), media_type="audio/mpeg", filename=path.name)


@app.on_event("startup")
def _startup() -> None:
    """Prepare the database, demo WAVs and low-bitrate renditions."""
    database.init_db()
    demo_audio.ensure_demo_wavs(MEDIA_DIR)
    tracks, _playlists, _favorites = catalogue.load_catalogue()
    renditions.ensure_renditions(MEDIA_DIR, tracks)


@app.get("/v1/health")
def health() -> dict[str, int | str]:
    return {"ok": 1, "source": SOURCE}


@app.get("/v1/home", response_model=ItemsResponse)
def home() -> ItemsResponse:
    if _use_spotify():
        try:
            items = spotify_source.search("top hits", SPOTIFY_LIMIT, 0)
            return ItemsResponse(items=items, next_page=-1)
        except Exception as exc:  # network/auth error -> empty, not a crash
            return JSONResponse({"items": [], "next_page": -1, "error": str(exc)[:120]},
                                status_code=200)
    if _use_musicapi():
        try:
            items = musicapi_source.search(
                musicapi_source.HOME_QUERY, SPOTIFY_LIMIT, 0
            )
            _remember_musicapi(items)
            return ItemsResponse(items=[_public(i) for i in items], next_page=-1)
        except musicapi_source.MusicApiError as exc:
            return JSONResponse({"items": [], "next_page": -1, "error": str(exc)[:120]},
                                status_code=200)
    items = database.home_tracks()
    for item in items:
        item["format"] = renditions.format_for(MEDIA_DIR, item["id"])
    return ItemsResponse(items=items, next_page=-1)


@app.get("/v1/search", response_model=ItemsResponse)
def search(
    q: str = Query(default="", max_length=100),
    page: int = Query(default=0, ge=0),
) -> ItemsResponse:
    if _use_spotify():
        try:
            items = spotify_source.search(q, SPOTIFY_LIMIT, page * SPOTIFY_LIMIT)
            next_page = page + 1 if len(items) >= SPOTIFY_LIMIT else -1
            return ItemsResponse(items=items, next_page=next_page)
        except Exception as exc:
            return JSONResponse({"items": [], "next_page": -1, "error": str(exc)[:120]},
                                status_code=200)
    if _use_musicapi():
        try:
            items = musicapi_source.search(q, SPOTIFY_LIMIT,
                                           page * SPOTIFY_LIMIT)
            _remember_musicapi(items)
            next_page = page + 1 if len(items) >= SPOTIFY_LIMIT else -1
            return ItemsResponse(items=[_public(i) for i in items],
                                 next_page=next_page)
        except musicapi_source.MusicApiError as exc:
            return JSONResponse({"items": [], "next_page": -1, "error": str(exc)[:120]},
                                status_code=200)
    items, next_page = database.search_tracks(q, page)
    for item in items:
        item["format"] = renditions.format_for(MEDIA_DIR, item["id"])
    return ItemsResponse(items=items, next_page=next_page)


@app.get("/v1/track/{track_id}", response_model=TrackResponse)
def track(track_id: str) -> TrackResponse:
    if _use_musicapi():
        api_item = database.get_musicapi_track(track_id)
        if not api_item:
            raise HTTPException(status_code=404, detail="track not found")
        return TrackResponse(
            id=api_item["id"],
            title=api_item["title"],
            artist=api_item["artist"],
            duration_s=api_item["duration_s"],
            format="mp3",
            qualities=list(renditions.QUALITIES),
            license=f"MusicAPI ({musicapi_source.engine_label(api_item['engine'])})",
        )
    item = database.get_track(track_id)
    if not item:
        raise HTTPException(status_code=404, detail="track not found")
    item["format"] = renditions.format_for(MEDIA_DIR, track_id)
    item["qualities"] = list(renditions.QUALITIES)
    return TrackResponse(**item)


@app.get("/v1/playlist/{playlist_id}", response_model=ItemsResponse)
def playlist(
    playlist_id: str,
    page: int = Query(default=0, ge=0),
) -> ItemsResponse:
    if not database.playlist_exists(playlist_id):
        raise HTTPException(status_code=404, detail="playlist not found")
    items, next_page = database.playlist_tracks(playlist_id, page)
    for item in items:
        item["format"] = renditions.format_for(MEDIA_DIR, item["id"])
    return ItemsResponse(items=items, next_page=next_page)


@app.get("/v1/library/favorites", response_model=ItemsResponse)
def favorites(
    device: str = Query(default="demo", max_length=64),
    page: int = Query(default=0, ge=0),
) -> ItemsResponse:
    items, next_page = database.favorites(device, page)
    for item in items:
        item["format"] = renditions.format_for(MEDIA_DIR, item["id"])
    return ItemsResponse(items=items, next_page=next_page)


@app.post("/v1/library/favorites", response_model=OkResponse)
def add_favorite(req: FavoriteRequest) -> OkResponse:
    ok = database.add_favorite(req.device_id, req.track_id)
    if not ok:
        raise HTTPException(status_code=404, detail="track not found")
    return OkResponse(ok=1)


@app.delete("/v1/library/favorites/{track_id}", response_model=OkResponse)
def remove_favorite(
    track_id: str,
    device: str = Query(default="demo", max_length=64),
) -> OkResponse:
    database.remove_favorite(device, track_id)
    return OkResponse(ok=1)


@app.get("/v1/stream/{track_id}")
def stream(
    track_id: str,
    quality: int = Query(default=24),
) -> FileResponse:
    api_item = database.get_musicapi_track(track_id)
    if api_item:
        return _stream_musicapi(api_item, quality)
    if _use_spotify() and track_id.startswith("spotify:"):
        url = spotify_source.preview_url(track_id)
        if not url:
            raise HTTPException(status_code=404, detail="preview unavailable")
        data = spotify_source.fetch_preview_bytes(url)
        return Response(content=data, media_type="audio/mpeg")
    item = database.get_track(track_id)
    if not item:
        raise HTTPException(status_code=404, detail="track not found")
    if quality not in renditions.QUALITIES:
        quality = 24
    path, fmt = renditions.path_for(
        MEDIA_DIR, track_id, quality, item["source_file"]
    )
    if not path.exists() or path.stat().st_size == 0:
        raise HTTPException(status_code=404, detail="audio unavailable")
    return FileResponse(
        str(path),
        media_type=renditions.media_type(fmt),
        filename=path.name,
    )