"""Pydantic request/response models for the compact JSON API."""
from __future__ import annotations

from pydantic import BaseModel, Field


class TrackItem(BaseModel):
    id: str
    title: str
    artist: str
    duration_s: int
    format: str = "mp3"


class ItemsResponse(BaseModel):
    items: list[TrackItem]
    next_page: int = -1


class TrackResponse(TrackItem):
    qualities: list[int] = Field(default_factory=lambda: [16, 24, 32])
    license: str = ""
    source_url: str = ""


class FavoriteRequest(BaseModel):
    device_id: str = "demo"
    track_id: str


class OkResponse(BaseModel):
    ok: int = 1
