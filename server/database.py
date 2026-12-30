"""SQLite storage for catalogue metadata, playlists and favorites."""
from __future__ import annotations

import os
import sqlite3
from contextlib import contextmanager
from pathlib import Path
from typing import Any, Iterable, Iterator

from catalogue import load_catalogue

DB_PATH = Path(os.environ.get("SPOTIFY_DB", Path(__file__).with_name("spotify.db")))
PER_PAGE = 10


def connect() -> sqlite3.Connection:
    conn = sqlite3.connect(DB_PATH, timeout=15)
    conn.row_factory = sqlite3.Row
    conn.execute("PRAGMA foreign_keys = ON")
    return conn


@contextmanager
def db() -> Iterator[sqlite3.Connection]:
    conn = connect()
    try:
        yield conn
        conn.commit()
    finally:
        conn.close()


def init_db() -> None:
    DB_PATH.parent.mkdir(parents=True, exist_ok=True)
    tracks, playlists, favorites = load_catalogue()
    with db() as conn:
        conn.executescript(
            """
            CREATE TABLE IF NOT EXISTS tracks (
                id TEXT PRIMARY KEY,
                title TEXT NOT NULL,
                artist TEXT NOT NULL,
                duration_s INTEGER NOT NULL DEFAULT 0,
                source_file TEXT NOT NULL,
                license TEXT NOT NULL DEFAULT '',
                source_url TEXT NOT NULL DEFAULT '',
                position INTEGER NOT NULL DEFAULT 0
            );
            CREATE TABLE IF NOT EXISTS playlists (
                id TEXT PRIMARY KEY,
                title TEXT NOT NULL,
                position INTEGER NOT NULL DEFAULT 0
            );
            CREATE TABLE IF NOT EXISTS playlist_tracks (
                playlist_id TEXT NOT NULL,
                track_id TEXT NOT NULL,
                position INTEGER NOT NULL DEFAULT 0,
                PRIMARY KEY (playlist_id, track_id),
                FOREIGN KEY (playlist_id) REFERENCES playlists(id) ON DELETE CASCADE,
                FOREIGN KEY (track_id) REFERENCES tracks(id) ON DELETE CASCADE
            );
            CREATE TABLE IF NOT EXISTS favorites (
                device_id TEXT NOT NULL,
                track_id TEXT NOT NULL,
                added_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
                PRIMARY KEY (device_id, track_id),
                FOREIGN KEY (track_id) REFERENCES tracks(id) ON DELETE CASCADE
            );
            CREATE TABLE IF NOT EXISTS musicapi_tracks (
                id TEXT PRIMARY KEY,
                api_id TEXT NOT NULL,
                engine TEXT NOT NULL,
                title TEXT NOT NULL,
                artist TEXT NOT NULL,
                duration_s INTEGER NOT NULL DEFAULT 0,
                format TEXT NOT NULL DEFAULT 'mp3',
                stream_url TEXT NOT NULL DEFAULT '',
                updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
            );
            CREATE INDEX IF NOT EXISTS idx_tracks_title ON tracks(title);
            CREATE INDEX IF NOT EXISTS idx_tracks_artist ON tracks(artist);
            """
        )
        for pos, track in enumerate(tracks):
            conn.execute(
                """
                INSERT INTO tracks(id, title, artist, duration_s, source_file,
                                   license, source_url, position)
                VALUES(?,?,?,?,?,?,?,?)
                ON CONFLICT(id) DO UPDATE SET
                    title=excluded.title, artist=excluded.artist,
                    duration_s=excluded.duration_s,
                    source_file=excluded.source_file,
                    license=excluded.license, source_url=excluded.source_url,
                    position=excluded.position
                """,
                (
                    track["id"], track["title"], track["artist"],
                    int(track.get("duration_s", 0)), track["source_file"],
                    track.get("license", ""), track.get("source_url", ""), pos,
                ),
            )
        for pos, playlist in enumerate(playlists):
            conn.execute(
                """
                INSERT INTO playlists(id, title, position) VALUES(?,?,?)
                ON CONFLICT(id) DO UPDATE SET
                    title=excluded.title, position=excluded.position
                """,
                (playlist["id"], playlist["title"], pos),
            )
            conn.execute("DELETE FROM playlist_tracks WHERE playlist_id=?",
                         (playlist["id"],))
            for tpos, track_id in enumerate(playlist.get("track_ids", [])):
                conn.execute(
                    """
                    INSERT OR IGNORE INTO playlist_tracks
                        (playlist_id, track_id, position)
                    VALUES(?,?,?)
                    """,
                    (playlist["id"], track_id, tpos),
                )
        for device_id, track_ids in favorites.items():
            for track_id in track_ids:
                conn.execute(
                    "INSERT OR IGNORE INTO favorites(device_id, track_id) VALUES(?,?)",
                    (device_id, track_id),
                )
        conn.commit()


def _track_dict(row: sqlite3.Row) -> dict[str, Any]:
    return {
        "id": row["id"],
        "title": row["title"],
        "artist": row["artist"],
        "duration_s": int(row["duration_s"]),
    }


def _page(rows: Iterable[sqlite3.Row], page: int) -> tuple[list[dict[str, Any]], int]:
    rows = list(rows)
    more = len(rows) > PER_PAGE
    items = [_track_dict(r) for r in rows[:PER_PAGE]]
    return items, (page + 1 if more else -1)


def home_tracks() -> list[dict[str, Any]]:
    with db() as conn:
        rows = conn.execute(
            "SELECT * FROM tracks ORDER BY position, id LIMIT ?", (PER_PAGE,)
        ).fetchall()
    return [_track_dict(r) for r in rows]


def search_tracks(query: str, page: int) -> tuple[list[dict[str, Any]], int]:
    q = query.strip().lower()
    offset = max(0, page) * PER_PAGE
    with db() as conn:
        if q:
            rows = conn.execute(
                """
                SELECT * FROM tracks
                WHERE instr(lower(title), ?) > 0 OR instr(lower(artist), ?) > 0
                ORDER BY position, id LIMIT ? OFFSET ?
                """,
                (q, q, PER_PAGE + 1, offset),
            ).fetchall()
        else:
            rows = conn.execute(
                "SELECT * FROM tracks ORDER BY position, id LIMIT ? OFFSET ?",
                (PER_PAGE + 1, offset),
            ).fetchall()
    return _page(rows, max(0, page))


def get_track(track_id: str) -> dict[str, Any] | None:
    with db() as conn:
        row = conn.execute("SELECT * FROM tracks WHERE id=?", (track_id,)).fetchone()
    if not row:
        return None
    item = _track_dict(row)
    item["license"] = row["license"]
    item["source_url"] = row["source_url"]
    item["source_file"] = row["source_file"]
    return item


def playlist_exists(playlist_id: str) -> bool:
    with db() as conn:
        row = conn.execute("SELECT 1 FROM playlists WHERE id=?", (playlist_id,)).fetchone()
    return row is not None


def playlist_tracks(playlist_id: str, page: int) -> tuple[list[dict[str, Any]], int]:
    offset = max(0, page) * PER_PAGE
    with db() as conn:
        rows = conn.execute(
            """
            SELECT t.* FROM playlist_tracks pt
            JOIN tracks t ON t.id = pt.track_id
            WHERE pt.playlist_id=?
            ORDER BY pt.position, t.id LIMIT ? OFFSET ?
            """,
            (playlist_id, PER_PAGE + 1, offset),
        ).fetchall()
    return _page(rows, max(0, page))


def favorites(device_id: str, page: int) -> tuple[list[dict[str, Any]], int]:
    offset = max(0, page) * PER_PAGE
    with db() as conn:
        rows = conn.execute(
            """
            SELECT t.* FROM favorites f
            JOIN tracks t ON t.id = f.track_id
            WHERE f.device_id=?
            ORDER BY f.added_at DESC, t.id LIMIT ? OFFSET ?
            """,
            (device_id[:64], PER_PAGE + 1, offset),
        ).fetchall()
    return _page(rows, max(0, page))


def add_favorite(device_id: str, track_id: str) -> bool:
    with db() as conn:
        exists = conn.execute("SELECT 1 FROM tracks WHERE id=?", (track_id,)).fetchone()
        if not exists:
            return False
        conn.execute(
            "INSERT OR IGNORE INTO favorites(device_id, track_id) VALUES(?,?)",
            (device_id[:64], track_id),
        )
        conn.commit()
    return True


def remove_favorite(device_id: str, track_id: str) -> None:
    with db() as conn:
        conn.execute(
            "DELETE FROM favorites WHERE device_id=? AND track_id=?",
            (device_id[:64], track_id),
        )
        conn.commit()


def upsert_musicapi_track(item: dict[str, Any]) -> None:
    """Remember a MusicAPI result so its short id can be streamed later."""
    with db() as conn:
        conn.execute(
            """
            INSERT INTO musicapi_tracks
                (id, api_id, engine, title, artist, duration_s, format,
                 updated_at)
            VALUES(?,?,?,?,?,?,?,CURRENT_TIMESTAMP)
            ON CONFLICT(id) DO UPDATE SET
                api_id=excluded.api_id,
                engine=excluded.engine,
                title=excluded.title,
                artist=excluded.artist,
                duration_s=CASE WHEN excluded.duration_s > 0
                                THEN excluded.duration_s
                                ELSE musicapi_tracks.duration_s END,
                format=excluded.format,
                updated_at=CURRENT_TIMESTAMP
            """,
            (
                item["id"], item["api_id"], item["engine"], item["title"],
                item["artist"], int(item.get("duration_s", 0)),
                item.get("format", "mp3"),
            ),
        )
        conn.commit()


def get_musicapi_track(track_id: str) -> dict[str, Any] | None:
    with db() as conn:
        row = conn.execute(
            "SELECT * FROM musicapi_tracks WHERE id=?", (track_id,)
        ).fetchone()
    if not row:
        return None
    return {
        "id": row["id"],
        "api_id": row["api_id"],
        "engine": row["engine"],
        "title": row["title"],
        "artist": row["artist"],
        "duration_s": int(row["duration_s"]),
        "format": row["format"],
        "stream_url": row["stream_url"],
    }


def set_musicapi_stream(track_id: str, url: str) -> None:
    with db() as conn:
        conn.execute(
            "UPDATE musicapi_tracks SET stream_url=?, updated_at=CURRENT_TIMESTAMP "
            "WHERE id=?",
            (url, track_id),
        )
        conn.commit()


def set_musicapi_duration(track_id: str, duration_s: int) -> None:
    if duration_s <= 0:
        return
    with db() as conn:
        conn.execute(
            "UPDATE musicapi_tracks SET duration_s=? WHERE id=?",
            (int(duration_s), track_id),
        )
        conn.commit()
