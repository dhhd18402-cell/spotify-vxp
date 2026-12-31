# Spotify MRE (v37: PocketBot AI)

A native **Spotify client for Nokia 3310 2G** with **PocketBot on-device AI** for smart recommendations, seamless playback, and extreme 2G optimization.

## v37 Highlights: PocketBot AI
- **PocketBot on-device AI**: Smart recommendations via z87.ai collaborative filtering API
- **On-device preference learning**: POCKETBOT.PRF stores artist/genre/track weights
- **Smart next-song preloading**: Metadata + cover art + lyrics preloaded while current song plays
- **z87.ai recommendations**: Similar/opposite/explore modes, popular/known/deep/obscure pools
- **Multi-source lyrics**: LRCLIB → Genius → Musixmatch fallback with synced timestamps
- **Cover art**: 32x32 JPEG from Last.fm/MusicBrainz (<800 bytes)
- **Lyrics timing fix**: Synced to actual audio position via `audio_time_ms()`
- **16kbps mono quality**: New ultra-low quality option for 2G/EDGE
- **Seamless next-song transition**: Preloaded metadata enables instant next song
- **Playback controls**: Rewind 10s / FF 10s / Replay / Loop track/playlist when buffered
- **On-device preference learning**: Artist/genre/track weights persisted to `POCKETBOT.PRF`
- **LRU cache**: 64 entries, 512 bytes each, 30-min TTL
- **16/24/32 kbps quality selector**: Three quality tiers

## Quick Start
1. Copy `Spotify.vxp` to your Nokia 3310 2G (via Bluetooth/USB)
2. Create `E:\SPOTIFY.CFG` with:
   ```
   server=https://your-backend.example.com
   quality=24
   ```
3. Launch the app and enjoy!

## Architecture
- **Phone-first**: Zero server dependency for core features
- **PocketBot AI**: Runs entirely on Nokia 3310 2G (8MB RAM)
- **Direct API calls**: z87.ai, Last.fm, LRCLIB, Genius, MusicBrainz
- **On-device learning**: Preferences stored in `E:\POCKETBOT.PRF`
- **Extreme 2G optimization**: 16kbps mono, aggressive caching, request coalescing

## Build
```bash
make -j4
python3 tools/patch_vxp_imsi.py --no-backup <15-digit-IMSI> Spotify.vxp
```

## PocketBot AI
- **Recommendations**: z87.ai collaborative filtering (similar/opposite/explore modes)
- **Preference learning**: Artist/genre/track weights in `POCKETBOT.PRF`
- **Cache**: 64 entries, 512 bytes each, 30-min TTL
- **Preloading**: Next song metadata + cover + lyrics while current plays

## Quality Options
| Quality | Bitrate | Use Case |
|---------|---------|----------|
| 16 kbps | 16 kbps mono | 2G/EDGE, poor signal |
| 24 kbps | 24 kbps mono | Standard 2G (default) |
| 32 kbps | 32 kbps mono | Good 2G / 3G |

## PocketBot AI Features
- **Recommendations**: z87.ai collaborative filtering (similar/opposite/explore)
- **Preference learning**: Artist/genre/track weights in `POCKETBOT.PRF`
- **Cache**: 64 entries, 512 bytes each, 30-min TTL
- **Preloading**: Next song metadata + cover + lyrics while current plays
- **Playback controls**: Rewind 10s / FF 10s / Replay / Loop track/playlist when buffered

## Lyrics
- **Sources**: LRCLIB → Genius → Musixmatch fallback
- **Sync**: Timestamps synced to `audio_time_ms()` for accurate highlighting
- **Format**: LRC with `[mm:ss.xx]` timestamps

## Cover Art
- **Sources**: Last.fm / MusicBrainz Cover Art Archive
- **Size**: 32x32 JPEG (<800 bytes)
- **Loading**: Progressive (metadata first, then image)

## Testing
```bash
cd tools/host_sim && make run
# Individual tests: ./host_sim search | stream_real | download | lyrics
```

---

# Spotify VXP (unofficial, Spotify-inspired MRE music client)

A native MediaTek MRE `.vxp` music client for the Nokia 3310 2G (2017).
v36 adds an official JioSaavn **Lyrics** screen (press **3** from Track or
Now Playing): line-wrapped lyrics, a highlighted current line based on
playback progress, auto-scroll, queued fetching while audio downloads, and
clear no-lyrics/network messages. The default **direct mode** runs entirely
on the phone: it searches JioSaavn
over plain HTTP, downloads a low-bitrate AAC stream, and plays it with the
native media player. No PC, Python server, or ffmpeg is required. The global
JioSaavn catalogue is fetched from the official `api.php` endpoint over
HTTPS using an embedded BearSSL TLS 1.2 client; v25 title-matched song
searches use the RSA-certified `jiosaavn.com` endpoint (sending
`Host: www.jiosaavn.com`) before the plain-HTTP Workers, and its classic
DES-encrypted media URLs are decrypted on the phone. v25 fixes the HTTPS
response stage that made v24 stop after `TLS OK`: the real JioSaavn reply
carries ~2.1 KB of Set-Cookie/CSP headers (the old 2 KB buffer rejected it
as `HEADER TOO LARGE`), and the server-close path now drains the remaining
BearSSL records before EOF. v26 cuts search and load waits: JSON requests
send `Accept-Encoding: gzip` and a built-in DEFLATE/gzip decoder expands
the reply on the phone (official JioSaavn search body ~19 KB → ~3.3 KB,
Workers ~28 KB → ~3.5 KB, iTunes ~1.5 KB → ~0.65 KB), and playback no longer
waits a fixed 20 seconds — it starts as soon as the MP4 `moov` table plus
~1.5 s of AAC audio have arrived (1 s minimum), which is typically several
seconds earlier on EDGE.

## Quick start

**Package:** [`Spotify.vxp`](Spotify.vxp) — version 36, 467,792 bytes.
SHA-256: `7c8772c516e94afe0881af5081942f3954eb79a05be68cbb8eaefb376256a9e3`

The committed VXP uses a **placeholder IMSI** (`001010123456789`, stored as
`9001010123456789`) so no personal SIM identifier is published. Series 30+
phones require the VXP to be signed for the inserted SIM's IMSI: personalize
your local copy before installing with VXPatch or
`python3 tools/patch_vxp_imsi.py --no-backup <15-digit-IMSI> Spotify.vxp`.
Do not commit a personalized copy or your real IMSI.

1. Personalize `Spotify.vxp` for your own SIM if needed (see above), then copy
   it to the phone's SD card / transfer folder, or install it with Nokia
   Phone Suite. Keep the file name unchanged. If the phone refuses to replace
   an older install, delete the old Spotify app first.
2. Enable GPRS/EDGE data. No PC, server, account, or config file is required:
   direct mode is the default.
3. Open **Spotify**. The Home badge must say **DIRECT V36** (Track footer
   shows `3LYR`). Choose **Discover** or **Search**, open a result, and press
   the left soft key to download and play.
4. Optional config: create `E:\SPOTIFY.CFG` (or `C:\SPOTIFY.CFG`) with
   `quality=32` (default, 96 kbps AAC), `quality=24` (48 kbps), or
   `quality=16` (12 kbps). Set `server=demo` for the offline demo catalogue;
   leave `server` empty/absent for direct mode. The same options are
   available in **Settings > Source / server** and **Settings > Audio quality**.
5. With a track open or playing, press **3** to open **Lyrics** (v36).

Requirements: Nokia 3310 2G (2017) or compatible MediaTek MRE phone, a
working GPRS/EDGE connection for online search/playback, and free space on
the memory card for temporary and offline audio (up to 6 MB per download).

Version 17 keeps the raw TCP/CMNET transport that gpt.vxp uses on this
phone (`vm_tcp_connect(host, 80, VM_TCP_APN_CMNET, ...)`), but it tries
several transports in order:

1. the API hostname directly (normal origin-form HTTP request),
2. two hard-coded Cloudflare A records (skips DNS; Cloudflare routes by
   the `Host:` header),
3. the carrier WAP proxy from `vm_get_default_apn_info`, if present, using
   an absolute-form GET over CMNET and then CMWAP.

The stock async HTTP stack is not used for direct mode. If one transport
fails, the next one is tried; the final error includes the attempt number
(for example `5/5 CONNECT TIMEOUT`; without a configured proxy the count is
usually 3). Version 13 fixed the v12 attempt-table bug that silently dropped
the proxy attempts after the two IP addresses. Version 14 fixed the direct
download write path: `vm_file_write()` returns the number of bytes written
(positive) on success, but v13 treated every positive return as an error, so
the first received audio chunk produced `WRITE FAILED`. Version 15 fixes the
matching read checks: `vm_file_read()` also returns a positive byte count on
success, but v14 treated that as failure. That broke the in-place 3GP brand
patch and the MP4-to-ADTS AAC extractor, producing `PLAYBACK FAILED E63`
after a complete download. Version 16 added the same multi-transport retry to
the audio CDN: `aac.saavncdn.com` is tried by hostname, then by its two
current Akamai A records, then through the carrier WAP proxy. Version 17
introduced the plain-HTTP Worker APIs for the India catalogue plus a TLS
fallback for the global catalogue. Version 21 Global replaces the now-dead
Vercel edge (`saavnx.vercel.app`, which started returning HTTP 402
DEPLOYMENT_DISABLED) with JioSaavn's official `www.jiosaavn.com/api.php`
search endpoint over HTTPS, and decrypts its classic
`encrypted_media_url` values on the phone (base64 + DES-ECB, key
`38346591`). It uses an iTunes artist lookup plus on-device
play-count/artist filtering to reject cover/karaoke results for song-title
searches, de-duplicates results, and adds persistent offline downloads in
**My Music > Downloads**. Discover and generic/artist searches keep the
whole ranked page rather than collapsing to one canonical artist. Version
20 Elite added always-on **20-second streaming preload**, and Version 22
Stream makes it actually start playing mid-download: once ~20 s have
elapsed and enough data has arrived, the app parses the MP4 sample tables
and extracts complete AAC-LC frames into ADTS chunks as bytes reach the
phone, playing each chunk through the native AAC player (`vm_audio_play_bytes`,
with an AAC-file fallback). Playback therefore begins without waiting for a
complete MP4 file or for 100%; if the network falls behind, it rebuffers
and resumes from the next unplayed AAC frame instead of restarting. When
the download finishes, the remaining chunks keep playing without a
restart. When a track ends it auto-plays a random *different* result from
the current results list, preferring the same artist; key **6** on NOW
PLAYING does the same manually. The download index is written to both
`E:\SPOTIFY.DL` and `C:\SPOTIFY.DL` and merged on load, so multiple
downloads survive drive changes and restarts. The old full-buffer wait
option was removed. Version 23 Global routes title-matched song searches
to the official HTTPS API first through `jiosaavn.com` (RSA certificate,
`Host: www.jiosaavn.com`) instead of the ECDSA-only `www.jiosaavn.com`
edge, ranks studio originals above live/remix/acoustic versions even when
those have similar play counts, keeps the plain-HTTP Workers for
Hindi/Discover and as fallback, and fixes audio routing so headphones
plugged in no longer play from both the loudspeaker and headphone jack
simultaneously (removed `VM_DEVICE_SPEAKER_BOTH`). Version 24 embeds a
BearSSL TLS 1.2 client (over the same raw `vm_tcp_*` sockets) because the
Nokia 3310 2G firmware's `vm_ssl` stack is from the TLS 1.0/1.1 era and
cannot complete a modern handshake (`TLS FAIL`). The VXP now carries its
own TLS 1.2 engine and trust anchors (including the GoDaddy root that signs
`*.jiosaavn.com`), with SNI and RTC/fixed-time handling. Version 25 fixes
the BearSSL response path: `NET_HEADER_MAX` is raised from 2048 to 6144 for
JioSaavn's ~2.1 KB headers, pending TLS records are drained before EOF when
the server closes the TCP connection, the handshake timer starts after TCP
connect, the JSON response timeout starts only after the request is sent,
and the TLS status line is reset at the start of every HTTPS attempt instead
of showing a stale `TLS OK`. Version 26 adds the on-device gzip decoder
(`src/inflate.c`), sends `Accept-Encoding: gzip` on JSON searches, lowers
the streaming preload gate to 1 s / 24 KB plus the adaptive 1.5 s audio
ahead check (instead of a fixed 20 s wait), and skips retrying the second
official HTTPS host after the first already answered. Version 27 fixes the
"Shape of You" → Piyush Bhavnani cover regression: user searches now go
directly to the official global HTTPS catalogue instead of waiting on the
flaky Apple iTunes metadata request, filter results by query-title match and
play count on-device, reject near-zero-play Workers cover uploads, and never
fall through to a Workers cover when the official catalogue already answered
and only found a rejected cover (e.g. "someone like you" → NO OFFICIAL MATCH).
Version 28 makes the Audio quality setting actually change the source
bitrate: official `encrypted_media_url` values always decrypt with a
`_96.mp4` tag, so v27 played the same 96 kbps stream even when 12 kbps or
48 kbps was selected; v28 rewrites the tag to `_12.mp4`, `_48.mp4` or
`_96.mp4` matching the setting. Version 29 pins two verified official
catalogue recordings at the top of **Discover** — *Shape of You* by Ed Sheeran
and *Believer* by Imagine Dragons — and uses those same official AAC streams
as a fallback for exact searches of those titles when the global HTTPS reply
fails or rejects the Workers catalogue; the result line shows
**OFFICIAL CACHE** instead of `NO OFFICIAL MATCH` or a Worker cover. It also
initialises BearSSL before TCP connect (matching the phone-proven
`peanut.vxp` order), raises the HTTPS header buffer to 8 KB and the
TLS/JSON budget to 60 s total / 30 s idle, retries an official request with
`Accept-Encoding: identity` after `GZIP FAIL`, fixes `success:false` handling so
it cannot mark the official catalogue as successful, and adds a persistent
**LAST OFFICIAL** diagnostic line in Settings. Version 30 adds direct-mode
pagination: a full result page shows a **More results...** row, and selecting
it fetches the next page from the same host (official `p=2,3,...` or Worker
`page=2,3,...`), applies the same filters, removes duplicates across pages,
and appends up to 48 tracks per search. A failed More request keeps the
current list so it can be retried, and the row disappears after a short page
or a page that yields no new rows. Version 30 also adds literal-IP fallback
attempts for the official HTTPS hosts (`jiosaavn.com` → `20.157.202.72`,
`www.jiosaavn.com` → `23.212.164.88/.90`) with a shorter literal connect
timeout, updates the Worker fallback IPs to current Cloudflare records, and
skips the second official host once one official host has already been tried
so a broken route cannot stack two full official timeouts. Version 31 fixes a
Worker fallback leak: rows with missing `playCount` are parsed as zero, and a
lone zero-play cover (for example "Blinding Lights" by Jackey Mishra) could
survive after the other Worker rows were rejected as instrumental/cover
metadata. Non-official Worker results for a title-matched query now reject
all-zero-play pages too, so the cover is dropped and the query reports
`NO OFFICIAL MATCH` instead of displaying a fake cover. Version 32 extends
the official-cache safety net beyond Discover pins: exact `blinding lights`
searches fall back to the official The Weeknd recording (`OFFICIAL CACHE`),
and exact `the end of the world` / `end of the world` searches fall back to
two official recordings — the current Sienna Spiro release and the Skeeter
Davis classic — so those queries no longer appear empty when the phone's
official HTTPS request fails. Both v32 cached streams are tokenless official
Saavn CDN AAC paths verified at 48 and 96 kbps. Version 33 fixes the next
failure exposed by that diagnostic: the phone reported **LAST OFFICIAL** as
`JIO OK 0 rows rejected`, meaning the official HTTPS request, gzip decode,
and JSON parse had all succeeded, but every official result lost its media
URL. The classic API supplies only `encrypted_media_url` (DES-ECB, key
`38346591`); the old code called the firmware's optional
`vm_des_set_key()` / `vm_des_decrypt()`, and when that call failed on the
phone every row was skipped as if it had no download URL. v33 embeds a small
self-contained DES-ECB decryptor instead, so live official search results
keep their `aac.saavncdn.com` URLs without relying on the firmware DES
module. For any still-empty official page, Settings now prints a compact
second diagnostic line `rN tN bN uN kN`: parsed raw rows, title matches,
metadata-filter rejects, URL/decrypt rejects, and kept rows. Version 34 adds
official cached fallbacks for two more exact-title searches that failed on
the phone while artist-name searches still listed the songs: `in the end` /
`intheend` serves Linkin Park's official *Hybrid Theory* recording, and
`billie jean` / `billiejean` serves Michael Jackson's official recording,
both with status **OFFICIAL CACHE**. The two tokenless Saavn CDN AAC paths
were verified at 48 and 96 kbps (`206 Partial Content`, `audio/mp4`). The
phone-side reason the exact-title live request fails with `NETWORK ERROR`
while artist searches work could not be reproduced on the host, so the
Settings lines remain the next diagnostic step if other exact titles fail.
Version 35 fixes the broader official-search failure instead of adding more
per-query caches. When an official `search.getResults` reply is empty or all
of its rows are rejected as unrelated, the app makes one bounded official
`autocomplete.get` request, extracts a whole-word/prefix (or one-edit typo)
title correction, and retries the official search with the corrected query.
This recovers missing-space and typo titles such as `deathnote` →
`DEATH NOTE` and `smellsliketeenpirit` → `Smells Like Teen Spirit`. The
official search parser now scores title, album, artist and language matches
separately: exact title matches rank first, soundtrack/OST album matches
stay eligible alongside the anchor artist (for example `DEATH NOTE Original
Soundtrack` rows `L no Theme`, `Kyrie`, `the WORLD (TV Size)` and
`Light no Theme`), and generic artist/language queries (`arijit singh`,
`hindi songs`, `romantic songs`, `linkin park`) keep their relevant page.
Unrelated fuzzy results such as `deathote` → Telugu `Dethadi` /
`Chukkala Chunni` are rejected with `NO OFFICIAL MATCH`. Once an official
host has answered a search (even with zero rows), the app never falls
through to a Worker cover page, and stale cross-host parser state can no
longer turn a Worker row into an official title match. Legitimate low-play
official catalogue tracks are trusted; the low-play/zero-play cover guard
still applies to non-official Workers. All v34 caches and fallbacks remain.

The HTTPS transport uses `vm_tcp_connect()` / `vm_tcp_read()` /
`vm_tcp_write()` over raw TCP, not the stock async HTTP stack (that stack
accepts requests on this phone but never delivers data) and no longer the
firmware `vm_ssl_*` API. Open **Settings > Source / server** to see the
last TLS result: `TLS OK`, `TLS FAIL`, `TLS TIME` (certificate validity
clock mismatch), or `TLS CERT` (untrusted chain). Below that, the
**LAST OFFICIAL** line records the outcome of the most recent official
request (`jio`/`www`, OK/FAIL, HTTP/TLS error or parsed count), even when a
Workers result supplied the visible list. When an official page is parsed
but yields zero rows, a compact line below it reports `rN tN bN uN kN`
(raw rows, title matches, metadata rejects, URL/decrypt rejects, kept rows). The audio URLs returned by the
official API are `https://aac.saavncdn.com/...` links; the app converts them
to `http://` before downloading, as with the Worker results.


An optional FastAPI + SQLite backend and an offline demo catalogue are still
included. The backend is only needed for server-side MP3 transcoding or your
own licensed catalogue.

> Not an official Spotify product. Direct mode uses an unofficial JioSaavn
> search API (the official classic HTTPS catalogue with plain-HTTP Worker
> fallback), embedded official catalogue entries for the two Discover pins /
> exact-title fallback, and a third-party audio CDN. It is for personal use;
> you are responsible for complying with their terms and local law. The APIs
> can stop working at any time. A failed online request now shows a persistent
> **NETWORK ERROR** instead of silently replacing the list with demos; the
> offline catalogue is available only when the source is set to `demo`. Demo
> audio is original and synthesized.

## Direct mode (default, no server)

1. Install `Spotify.vxp` on the phone.
2. Enable a working GPRS/EDGE data connection.
3. Open the app and choose **Discover**, or use **Search**.
4. Select a result and press the left soft key. The phone downloads the track
   and then plays it.
5. To keep a song, open the track and press **2** (or long-press **OK** on a
   list row). It is saved in **My Music > Downloads** and can be replayed
   without data.
6. With a track open or playing, press **3** to open **Lyrics**. In the lyrics
   screen, **5** pauses/plays, **4** skips back, **6** plays a random similar
   track, **0** stops, Up/Down adjusts volume, and the right soft key returns
   without stopping the song.

How it works:

- For a user search, v33 and later ask JioSaavn's official global search over
  HTTPS first, using the RSA-certified alias
  `https://jiosaavn.com/api.php?__call=search.getResults&q=...&_format=json&_marker=0&limit=8`
  with an explicit `Host: www.jiosaavn.com` header. The `www.jiosaavn.com`
  name currently resolves to ECDSA-only Akamai edges that older Nokia TLS
  stacks reject, while `jiosaavn.com` reaches the same API origin with an
  RSA certificate. On the phone, a hostname connect/DNS failure falls back to
  a literal IP for that same official host (SNI and `Host:` are unchanged);
  once one official host has been tried, the duplicate second official host
  is skipped. Then it tries the plain-HTTP Worker APIs
  (`http://jiosaavn-api.uranophilelab.workers.dev/...` and
  `http://unofficial-jiosaavn-api.shreejaybhay26.workers.dev/...`), then
  `http://saavn.sumit.co/...`. The Workers carry the India-only catalogue
  (for example, about 85 cover/instrumental matches for "shape of you" and
  no Ed Sheeran), so they are only a fallback for searches now. For the
  known titles, v33+ does not wait on a second official host or fall through
  to a Worker cover when the first official attempt fails. The
  official response returns the international catalogue (Ed Sheeran /
  Atlantic Records UK as the first result for "shape of you"). Each
  result's `encrypted_media_url` is base64-decoded, DES-ECB decrypted with
  key `38346591` by the app's own DES implementation (no firmware `vm_des`
  dependency), unpadded, and converted from `https://` to `http://` for
  the phone's downloader. If the official request fails at any point for
  `shape of you` or `believer`, the app serves the verified official AAC
  entry with status **OFFICIAL CACHE** (never the Workers cover). Exact
  `blinding lights` falls back to The Weeknd's official recording,
  `the end of the world` falls back to both official versions (Sienna Spiro
  and Skeeter Davis), and v34's exact `in the end` / `billie jean` fall back
  to Linkin Park and Michael Jackson respectively.
- Search has not waited on the Apple iTunes metadata lookup since v27. If
  the query words match the title of a returned song (a specific song
  search such as "shape of you" or "someone like you"), non-matching hits
  are discarded, covers/remixes with the same title are ranked/filtered by
  studio originality and artist overlap, and near-zero-play uploads (such
  as the Workers' Piyush Bhavnani cover with playCount 4) are rejected.
  Generic queries (`hindi songs`) and artist names (`arijit singh`) whose
  results are song titles not matching the query keep the full ranked
  JioSaavn page. Discover still tries the plain-HTTP Workers first so Hindi
  picks load fast; v33 puts two pinned official-global rows (*Shape of You*
  — Ed Sheeran, *Believer* — Imagine Dragons) at the top before the Worker
  results and keeps them visible even if the Worker request fails. If the
  official catalogue already answered another song-title query and nothing
  passed the filters (for example "someone like you", where only the
  rejected "Hello I'm Adele" cover exists), the app shows
  **NO OFFICIAL MATCH** immediately instead of falling through to Workers
  covers. Exact `shape of you`, `believer`, `blinding lights`,
  `the end of the world`, `in the end`, and `billie jean` searches instead
  fall back to their embedded official entries with **OFFICIAL CACHE**. If
  every host fails on a generic load, an online load shows the error.
  v35's generic autocomplete recovery means a zero-row official page for a
  missing-space/typo query is retried once with the corrected official title
  instead of ending empty or using Worker covers. For any other title where
  the official reply is parsed but all rows are dropped, the compact
  `r/t/b/u/k` line in Settings identifies whether metadata filters (`b`) or
  media-URL extraction (`u`) removed them; `u > 0` on a live official page
  means URL decryption failed and should be reported with the line.
- Every result is filtered on the phone. The app matches against the full
  JioSaavn primary-artist list because the composer or lyricist is often
  listed first (for example "Amitabh Bhattacharya, Sachin-Jigar, Arijit
  Singh"). Case and punctuation are ignored, so `A.R. Rahman` matches
  `A R Rahman`, and `Adele` does not match `Hello I'm Adele`. Titles,
  albums, labels, artists, languages and page URLs containing `karaoke`,
  `cover`, `tribute`, `made famous`, `in the style of`, `originally
  performed`, `party tyme`, `ameritz`, `sunfly`, `instrumental`, `lofi`,
  `slowed`, `nightcore`, `unofficial`, `ringtone`, `workout`,
  `piano cover` and similar terms are rejected. For song-title searches,
  surviving results are ranked by studio originality first: live,
  remix, acoustic, unplugged, tour, version, demo and similar markers in
  the title or album are de-prioritized (unless the user searched for that
  marker), then by JioSaavn play count. This keeps the original studio
  single first even if a live or remix release has higher or similar play
  count. Official searches also retain soundtrack-album matches (rank 2)
  beside rows sharing the anchor artist, and trust legitimate low-play
  official catalogue entries; non-official Workers keep the tighter
  artist-overlap/low-play cover filters. Unrelated official rows (rank 4)
  are dropped rather than shown or sent to Worker fallback. If no host
  yields an official result, the app shows **NO OFFICIAL MATCH** instead of
  playing a cover. For generic/artist searches and Discover, results are
  ranked by studio originality then play count and de-duplicated; v35
  relevance uses title, album, artist and language fields (ignoring generic
  browser words such as `songs`/`music` in field matching) without reducing
  generic/artist pages to one canonical artist; low-play pages are still
  shown instead of being discarded.
- Duplicate title/artist pairs (the same song on several albums) are
  removed after ranking, so the highest-ranked studio original (then most
  played) release survives. Pagination applies the same filters and removes
  duplicates against earlier pages as well.
- Direct search pagination: a result page appends a **More results...** row
  when it looks full (official 10 raw rows, Worker 8 raw rows) and fewer
  than 48 rows are loaded. Selecting it requests the next page from the same
  host (`&p=N` for official, `&page=N` for Workers) and appends new rows. A
  failed request leaves the current list and More row intact for retry; a
  short or empty page clears the row.
- Requests use raw TCP (`vm_tcp_connect`/`read`/`write`). The first attempt
  is CMNET with the hostname passed straight to `vm_tcp_connect`, matching
  gpt.vxp. Official HTTPS attempts also include literal-IP fallbacks with a
  short connect timeout, and plain-HTTP Worker attempts skip DNS with current
  Cloudflare IPs or use the carrier WAP proxy.
- Normal direct requests use origin-form (`GET /path HTTP/1.1`) plus a
  `Host:` header. When connecting to the official alias `jiosaavn.com`,
  the TLS hostname stays `jiosaavn.com` (RSA certificate) while the HTTP
  `Host:` header is overridden to `www.jiosaavn.com` so Apache selects the
  official vhost. Proxy attempts use absolute-form
  (`GET http://host/path HTTP/1.1`), which is required by WAP gateways.
- The client reads the `downloadUrl` quality list from each result and picks
  a bitrate that fits its **6 MB** download cap. The official classic
  `api.php` response has no `downloadUrl` list; its `encrypted_media_url`
  decrypts to a single 96 kbps AAC file on the Saavn CDN, which is used
  directly (and fits the 6 MB cap for ordinary song lengths).
- Audio CDN links are converted from `https://` to `http://`. The same AAC
  files are served over plain HTTP by `aac.saavncdn.com`, so the phone can
  download them without TLS. If the hostname connection fails, v17 retries
  the two Akamai addresses `103.216.204.10` and `103.216.204.26` with the
  same `Host:` header, then the WAP proxy.
- Normal playback is buffered to `E:\SPOTTMP.3gp` (or `C:\SPOTTMP.3gp` if
  the memory card is unavailable). Persistent downloads use
  `E:\SPOTDL01.3gp` through `E:\SPOTDL08.3gp` (or the same names on `C:`).
  The `.3GP` extension is used because this phone rejects `.MP4`; the payload
  is still audio-only AAC. The MP4 `ftyp` brand is rewritten from
  `isom`/`mp41` to `3gp4` in place before playback.
- Downloaded songs are indexed in `E:\SPOTIFY.DL` (or `C:\SPOTIFY.DL`).
  Eight slots are available. In **Downloads**, press **1** or long-press
  **OK** to delete a song and its file.
- If the MRE media layer rejects the AAC-in-MP4/3GP container, v17 parses
  the sample tables and extracts the AAC-LC frames into
  `E:\SPOTTMP.aac` (ADTS), then plays that through the native AAC path.
  The samples are not decoded or re-encoded.
- Demo clips are **44.1 kHz stereo MP3** played through
  `vm_audio_play_bytes()`, the same native API ABookPlayer uses. The old
  11.025 kHz PCM bitstream path is gone: this firmware returns failure for
  `vm_bitstream_audio_open_pcm`, which was the source of `AUDIO FAILED
  E101`. The demo path now works without the bitstream API and without
  writing a temporary file first.
- Adaptive streaming preload (v26) is true partial playback: as the download
  grows, the app reads the already-written bytes through the downloader's
  read-write handle (falling back to a committed read handle), parses the
  MP4 `moov` sample tables, and extracts complete AAC frames into ADTS
  chunks (192 KB max). Playback starts once at least 1 s has elapsed, at
  least 24 KB has arrived, the full `moov` table (41 KB for the 96 kbps
  stream) is present, and ~1.5 s of AAC audio is buffered. Earlier builds
  (v20–v25) waited a fixed 20 s instead. Each chunk plays via
  `vm_audio_play_bytes()` and is allowed to finish before the next is
  queued, so playback pauses and resumes at the next unplayed frame when
  the network is slower than 96 kbps. If the memory AAC player rejects a
  chunk, it is written to `E:\SPOTTMP.aac` (or `C:`) and played through
  the native AAC file path. On download completion the app never restarts
  or falls back to the complete 3GP while streaming is working. Full-buffer
  waiting was removed in v20; the old segmented `BUFFERING REST...`
  behavior was replaced in v22.

### Lyrics (v36)

Press **3** on the Track screen or on Now Playing to open the lyrics screen.
It asks the official JioSaavn lyrics endpoint through the same embedded
BearSSL alias used for search:

```
https://jiosaavn.com/api.php?__call=lyrics.getLyrics&lyrics_id=<songid>&_format=json&_marker=0&ctx=web6dot0
```

(connect to `jiosaavn.com`, send `Host: www.jiosaavn.com`, request gzip).
No third-party lyrics, server, or additional persistent cache is used; the
current song's lyrics live in RAM and are cleared when another track is
opened.

- The lyrics body is parsed as JSON, HTML entities and `<br>`/paragraph tags
  are decoded to real line breaks, and blank lines become small gaps. Long
  lines are wrapped to the phone's text width so they remain readable.
- The current line is drawn in green with a side bar and panel, and the view
  auto-centers/scrolls to keep it visible. Official JioSaavn lyrics have no
  per-line timestamps, so the highlighted line is **approximate**: playback
  progress is divided across lines proportional to their length. The
  highlight advances as the track plays, freezes while paused, and returns to
  line 1 when stopped. This build does not use a time-synced lyrics service.
- The app has one active HTTP/TLS request. If audio is still downloading,
  opening Lyrics shows `WAITING FOR AUDIO` with download progress and queues
  the lyric fetch; the fetch starts automatically when the audio download
  finishes. Leaving Lyrics with the right soft key returns to the previous
  screen, preserves the audio download and playback, and cancels only the
  pending lyric state. Reopening a track with loaded lyrics reuses them
  without another request.
- Lyrics UI: left soft key pauses/plays; **5** pauses/plays; **4** previous
  track; **6** next similar track; **0** stop; Up/Down volume; right soft key
  back. Track footer adds `3LYR`, and Now Playing adds `3LYR` beside its
  skip keys.
- Lyrics availability is partial in the official catalogue. Verified working:
  `Tum Hi Ho` (`aRZbUYD7`, romanized ASCII lyrics, 35 lines). Official
  responses for `Shape of You` (`wwSCc15h`), `Kesariya` (`KGfDrbWe`),
  `Believer` (`BeXBcbVK`) and `Death Note` (`Uw364VjX`) have no lyrics and
  show `NO LYRICS FOUND` / `Official lyrics missing`. A failed request shows
  `NETWORK ERROR` plus the short reason; leave and reopen Lyrics to retry.
  Demo and online-backend playback show `LYRICS UNAVAILABLE`.
- Some official lyrics are supplied only in Devanagari or another non-Latin
  script. The MRE ASCII font cannot draw them reliably, so the app shows
  `NO LYRICS FOUND` / `Non-Latin lyrics unsupported` instead of mojibake.
  This is a script limitation, not a network failure.

### Quality and data use

The existing quality setting maps to JioSaavn's AAC streams:

| Setting | Direct bitrate | Sample rate | Approx. size, 4 min |
|---------|----------------|-------------|---------------------|
| 16 kbps | 12 kbps AAC+   | 8 kHz       | ~360 KB             |
| 24 kbps | 48 kbps AAC+   | 22.05 kHz   | ~1.4 MB             |
| 32 kbps | 96 kbps AAC-LC | **44.1 kHz**| ~2.8 MB             |

The working `converter_1730135206704.3gp` on this phone uses AAC-LC at
44.1 kHz (with MPEG-4 Visual video). The 96 kbps JioSaavn stream is the
lowest one that matches that sample rate, so **32 (96 kbps) is the safe
default**. The 12/48 kbps streams are 8/22.05 kHz; the phone's native
decoder may reject them. Use them only if your phone plays them in the
video player.

The client caps one download at **6 MB**. Default is 32 (96 kbps). Long
tracks fall back to 48 above about 8 minutes, and 48 to 12 above about
16 minutes. At 96 kbps a 4-minute song takes roughly 2-5 minutes on EDGE,
depending on signal.

Direct search can load up to 48 results per query. The official `api.php`
returns 10 results per page (its `limit` parameter is ignored), and the
Workers return 8 per page. When a page is full, a **More results...** row
appears at the bottom; selecting it loads the next page from the same host
and appends only new rows after the same title/cover filters and cross-page
dedupe. The row disappears on a short page, when a page adds no new rows, or
when the 48-track cap is reached.

### Switching source

`E:\SPOTIFY.CFG` (or `C:\SPOTIFY.CFG`) is optional. The source is selected
from **Settings -> Source / server**:

| Value | Mode |
|-------|------|
| empty or `direct` | Direct JioSaavn mode (default) |
| `demo` (any case) | Offline embedded demo catalogue |
| `http://<host>:8000` | FastAPI backend |

If an earlier build left a server URL in the config, clear the field to return
to direct mode. In the on-phone editor, **hold the right soft key/DEL** to
erase the whole field, then press SAVE. Leading/trailing spaces and
`Direct`/`DEMO` are normalised automatically. The same file accepts
`quality=16`, `24`, or `32`.

The Home header/footer badge shows the active source and build: `DIRECT V36`,
`DEMO V36`, or `ONLINE V36`. If it says `ONLINE`, `DEMO`, or does **not** say
`V36`, you are not running this build. The v36 package is about 468 KB; if
you still see an older badge, delete the old app and install the new VXP.

### Audio error codes

v17 appends a code (and usually the native return code `R<n>`) to audio
failures so a phone test is diagnosable:

| Code | Meaning |
|------|---------|
| `E10` | The embedded demo MP3 clip was not found. |
| `E50` | Native file playback failed on every output device, and the memory/AAC fallback failed. `R<n>` is the last native return code. |
| `E60` | The demo fallback could not write its temporary MP3 file. |
| `E61` | `vm_audio_play_bytes()` rejected the embedded demo MP3 on every output device. |
| `E62` | Not enough RAM to copy the demo MP3. |
| `E63` | The MP4-to-ADTS AAC extraction failed after the native 3GP path was rejected. In v15 and later this should only happen if the MP4 is malformed/truncated or the phone cannot write `SPOTTMP.aac` (for example, the card is full). |

### Troubleshooting direct mode

Failed online loads keep the error on the list screen and change the left soft
key to **RETRY**. The toast/error text is the useful part:

| Message | Meaning |
|---------|---------|
| `1/4 DNS FAIL` etc. | The first number is the transport attempt and the second is how many attempts were configured. A missing proxy means the count is usually 3. The app automatically tries the next transport. |
| `DNS FAIL` / `DNS TIMEOUT` | The MRE resolver did not resolve the hostname. The app then tries hard-coded literal IPs (including the official HTTPS origin IPs) and any carrier WAP proxy. Check that GPRS/EDGE data works (open a web page in the phone browser) and the APN is active. |
| `CONNECT FAIL` / `CONNECT TIMEOUT` | TCP could not connect on this transport within the attempt timeout. The app then tries the next transport. If every attempt ends with this, direct TCP and the configured proxy are both unusable. |
| `SEND FAIL` / `READ FAIL` | The connection was established but the request or response failed. A partial audio file is discarded. |
| `CONNECTION LOST` | The server or carrier closed the connection before a response arrived. |
| `TIMEOUT` | The connection stalled for 30 seconds idle or 60 seconds total on a JSON/TLS request (audio: 45 seconds idle / 15 minutes total). |
| `INCOMPLETE` | The server closed the connection before sending the full `Content-Length`. A partial audio file is discarded. |
| `NO DATA` | The request completed but returned an empty body. |
| `HTTP 403` / `HTTP 429` / `HTTP 503` | The API or CDN blocked/rate-limited the request (Cloudflare often returns `429 error code: 1027`). The app tries the next transport, then reports the last result. The upstream API may be temporarily unavailable. |
| `HTTP 3xx` / `HTTP 4xx` / `HTTP 5xx` | The server redirected, blocked, or failed the request. The upstream API may be down. |
| `HTTPS AUDIO UNSUPPORTED` | An audio URL is HTTPS. The Saavn CDN links must be converted to plain `http://`; TLS is only used for the JSON API search. |
| `TLS FAIL` / `TLS TIME` / `TLS CERT` | Settings shows the last TLS result from the embedded BearSSL client. `TLS FAIL` means the handshake or connection timed out, `TLS TIME` means the certificate validity period did not match the phone clock, and `TLS CERT` means the chain did not validate against the embedded roots. Plain-HTTP Discover/Hindi still work, but Western songs may end at `NO OFFICIAL MATCH` because the India Workers do not carry the official recording and the official global search (`jiosaavn.com` with `Host: www.jiosaavn.com`) could not be reached. Open **Settings** and read **LAST OFFICIAL** for the official host, failure stage, and TLS status; exact known titles (`shape of you`, `believer`, `blinding lights`, `the end of the world`, `in the end`, `billie jean`) use **OFFICIAL CACHE** instead. |
| `GZIP FAIL` | The phone could not expand the compressed official reply. v33+ records the failure in **LAST OFFICIAL** and retries the same official host once with `Accept-Encoding: identity` before moving on or serving an official pin. |
| `RESPONSE TOO LARGE` | JSON exceeded 80 KB (unexpected for a search page). |
| `AUDIO TOO LARGE` | The chosen download exceeded 6 MB; lower the quality setting or choose a shorter track. |
| `NO STORAGE` | Neither `E:\SPOTTMP.3gp` nor `C:\SPOTTMP.3gp` (or the `SPOTDLxx` download name) could be created. Free some memory-card space or check the card lock. |
| `WRITE FAILED` | The file opened but a write failed. In v14 and later this is a real storage error (full card, card removed, or card lock), not the v13 return-value bug. |
| `NO OFFICIAL MATCH` | The query looked like a specific song title and no result passed the artist and cover filters. This happens when the official catalogue has no recording by that artist (for example, Adele's "Someone Like You": the official API returns only an OCA cover act called "Hello I'm Adele", which is rejected) or when the HTTPS global search could not be reached (`TLS FAIL`/`TLS TIME`/`TLS CERT` in Settings). Try a more specific title/artist; the app never substitutes a cover. Discover, artist-name, and generic searches do not end here; exact known titles listed above use **OFFICIAL CACHE** instead. |
| `ALREADY DOWNLOADED` | That song already has a slot in **My Music > Downloads**. |
| `DOWNLOAD LIST FULL` | All 8 download slots are used. Delete a song in Downloads first. |
| `DOWNLOAD FILE MISSING` | The index still lists a file that is gone from `E:\`/`C:`. Delete the row, then download again. |
| `PLAYBACK FAILED` | The download completed but the native 3GP player and the AAC extraction fallback both failed. Try 96 kbps first; if 96 fails, try 48/12 (they may not play), or use server mode. |
| `AUDIO FAILED` | The embedded 44.1 kHz MP3 demo was rejected by `vm_audio_play_bytes()`, the temporary-file fallback, and the native player. `R<n>` is the last native return code. |

Search/Discover never substitute the embedded demos on a network failure.
The demo tracks are 2-second 44.1 kHz stereo MP3 clips; choose source `demo`
to use them deliberately. See `AUDIO-TESTS-V2/README.txt` in the transfer
folder for the separate codec/container tests. ABookPlayer does **not** list
`.3gp`/`.mp4` files; use the phone's video player for those tests.

## Repository layout

| Path | Purpose |
|------|---------|
| `Spotify.vxp` | Prebuilt v36 package ready to copy to the phone (467,792 bytes). |
| `manifest.json` | VXP metadata: name `Spotify`, version `36`, placeholder IMSI, required RAM. |
| `Makefile` | Cross-build rules for the VXP. |
| `src/` | C client sources, embedded BearSSL TLS 1.2 engine/headers, trust anchors. |
| `tools/` | VXP packaging/validation scripts, certificate/audio helpers, host simulator and fixtures. |
| `server/` | Optional FastAPI + SQLite backend and catalogue adapters. |

The MediaTek MRE SDK is **not** included in this repository. Building needs
`arm-none-eabi-gcc` / `arm-none-eabi-g++` / `arm-none-eabi-objcopy`, Python 3,
and an MRE SDK (the Makefile defaults to `/home/dhiraj/vxp/MyApp/sdk`; override
with `MRE_SDK=/path/to/sdk`). The prebuilt `Spotify.vxp` needs none of these.

## Build the client (.vxp)

Requires the local MRE SDK at `/home/dhiraj/vxp/MyApp/sdk` (override with
`MRE_SDK=...`) and `arm-none-eabi-gcc`.

```
make            # produces Spotify.vxp
make check      # validate the packaged VXP
make release    # clean rebuild
```

`make` uses the placeholder IMSI in `manifest.json` so builds and validation
stay free of personal SIM identifiers. To build a copy for your own phone,
keep the real IMSI out of git and patch the built file locally instead:
`python3 tools/patch_vxp_imsi.py --no-backup <15-digit-IMSI> Spotify.vxp`.

The host simulator can exercise direct mode without a phone:

```
cd tools/host_sim
make
./host_sim direct          # canned Saavn response
./host_sim real            # uses out/direct.json (a real Worker-format response)
./host_sim download        # presses 2, saves a fake track, opens Downloads
./host_sim searchhttps "shape of you"  # official-first RSA alias + Host override
./host_sim searchdes "blinding lights"  # embedded DES decrypt (no vm_des)
./host_sim searchknown "shape of you"  # official failure -> official cached pin
./host_sim searchknown "blinding lights"  # official cache fallback
./host_sim searchknown "the end of the world"  # cache: 2 official versions
./host_sim searchknown "in the end"   # v34 cache: Linkin Park (also intheend)
./host_sim searchknown "billie jean"  # v34 cache: Michael Jackson (also billiejean)
./host_sim searchfallback "neon"  # official rejected; generic Worker succeeds
./host_sim searchdiag "shape of you"  # Settings LAST OFFICIAL diagnostic
./host_sim searchmore "neon"    # official pagination p=2/p=3 + dedupe
./host_sim searchmoreworker "neon"  # Worker fallback pagination
./host_sim searchlive "death note"  # captured official page 1 -> page 2
./host_sim searchcover "midnight city"  # zero-play Worker cover rejected
./host_sim searchalbum "death note"  # v35 soundtrack rows + anchor filter (5 rows)
./host_sim searchauto "deathnote"  # v35 official autocomplete recovery -> DEATH NOTE
./host_sim searchjunk "deathote"  # v35 unrelated typo rejected, no Worker fallback
./host_sim lyrics "tum hi ho"   # v36 lyrics UI, queue, parse, highlight, pause, stop
./host_sim fail                 # pinned Discover picks survive failure
rm -rf out/fs && ./host_sim stream  # streaming preload (needs local out/stream_fixture.3gp)
python3 bmp2png.py out

# Host-only live check of the exact embedded BearSSL engine + trust anchors:
gcc -O2 -I src/include -I src -o /tmp/bearssl_live_test \
    tools/bearssl_live_test.c src/bearssl_impl.c
/tmp/bearssl_live_test
```

The live-fixture modes read captured official JSON replies from `out/`:
`jiosaavn.json` (official results for `death note`), `autocomplete.json`
(official `autocomplete.get` reply for `deathnote`), `jiosaavn_junk.json` and
`autocomplete_junk.json` (the unrelated `deathote` results), and
`jiosaavn_p2.json` for `searchlive` pagination. `make clean` keeps those JSON
fixtures. The `lyrics` mode is self-contained: its captured official
`Tum Hi Ho` search/lyrics replies and no-lyrics failure reply are compiled
from `lyrics_fixture.h`, and it checks entity/escaped-tag/non-Latin parsing,
the queued-during-download transition, approximate highlight movement,
pause/resume, back-preserves-download, cached reopen and stop. It writes
screenshots `out/30_lyrics_*.bmp` through `out/39_lyrics_*.bmp`. The canned
stream/streaming tests assume a clean `out/fs` directory; remove saved test
tracks before rerunning them. `./host_sim stream` additionally needs a local
`out/stream_fixture.3gp` audio file (not committed to this repository); the
other canned tests use the embedded/demo responses and the committed JSON
fixtures. `./host_sim searchlive` exercises the committed official page-1 and
page-2 fixtures.

The host simulator compiles `api.c` with `-DHOST_SIM`, which keeps the
lightweight stubbed HTTPS transport for the canned request tests. The
production VXP uses the BearSSL TLS 1.2 path in `src/api.c` and the
entropy/time hooks in `src/bearssl_mre.c`.

### Verification status (v36)

Final checks on 2026-12-30:

- Clean cross-build (`make release`) completes with no errors and produces
  `Spotify.vxp` (467,792 bytes).
- `python3 tools/check_vxp.py Spotify.vxp` prints `VXP validation OK` with
  name `Spotify`, version `36`, required RAM 2048 KB, tag count 30.
- `tools/host_sim` rebuilds from source and passes all modes: `direct`,
  `real`, `download`, `searchhttps`, `searchdes`, `searchknown` (all cached
  titles), `searchfallback`, `searchdiag`, `searchmore`, `searchmoreworker`,
  `searchlive`, `searchcover`, `searchalbum`, `searchauto`, `searchjunk`,
  `lyrics`, `fail`, and (with the local fixture) `stream`.
- The v36 lyrics regression reports `host sim lyrics mode OK lines=35
  rows=59 highlight=17/31` and writes the `30_lyrics_*.bmp` through
  `39_lyrics_*.bmp` screenshots.

## Optional FastAPI backend

```
cd server
python3 -m pip install -r requirements.txt      # fastapi, uvicorn, pydantic
uvicorn app:app --host 0.0.0.0 --port 8000
```

If `python3 -m pip` is missing, install it first:
`sudo apt install python3-pip python3-venv`. Install `ffmpeg` as well for the
MusicAPI source (`sudo apt install ffmpeg`).

On startup the server creates `spotify.db`, synthesizes the demo WAVs, and
pre-encodes 16/24/32 kbps mono MP3 renditions (via `lameenc`, else `ffmpeg`,
else it serves the original 8 kHz WAV and reports `format: "wav"`).

### API

| Method | Path | Purpose |
|--------|------|---------|
| GET | `/v1/home` | Home tracks (first page) |
| GET | `/v1/search?q=&page=` | Paginated search (10/page) |
| GET | `/v1/track/{id}` | Track detail + available qualities |
| GET | `/v1/stream/{id}?quality=24` | Audio (progressive) |
| GET | `/v1/playlist/{id}?page=` | Paginated playlist |
| GET | `/v1/library/favorites?device=` | Favorites |
| POST | `/v1/library/favorites` | Add favorite `{device_id, track_id}` |
| DELETE | `/v1/library/favorites/{id}?device=` | Remove favorite |
| GET | `/v1/health` | Liveness |

### Configuration (environment variables)

- `SPOTIFY_SOURCE` - `local` (default), `spotify`, or `musicapi`.
- `SPOTIFY_CLIENT_ID` / `SPOTIFY_CLIENT_SECRET` - Spotify app credentials
  (required when `SPOTIFY_SOURCE=spotify`). Create an app at
  https://developer.spotify.com/dashboard.
- `SPOTIFY_CATALOGUE` - path to a JSON catalogue (licensed/private library).
- `SPOTIFY_DB` - SQLite path (default `server/spotify.db`).
- `SPOTIFY_MEDIA` - media/renditions directory (default `server/media`).
- `MUSICAPI_BASE` - MusicAPI deployment (default
  `https://musicapi.x007.workers.dev`).
- `MUSICAPI_ENGINE` - `seevn` (default), `gaama`, `hunjama`, `mtmusic`, or
  `wunk`.
- `MUSICAPI_HOME_QUERY` - query used by `/v1/home` (default `top hits`).

### Spotify source (30-second previews only)

```
export SPOTIFY_SOURCE=spotify
export SPOTIFY_CLIENT_ID=...
export SPOTIFY_CLIENT_SECRET=...
uvicorn app:app --host 0.0.0.0 --port 8000
```

The Spotify Web API returns **only a 30-second preview** per track, never the
full song. Full playback requires the Spotify SDK + Premium and cannot run on
an MRE VXP. The backend proxies the preview MP3 to the phone. Tracks with no
available preview are skipped. This is the maximum the API legally allows.

### MusicAPI source (community, upstream currently offline)

The adapter implements the contract documented by
[`mohd-baquir-qureshi/music-api`](https://github.com/mohd-baquir-qureshi/music-api):
`GET /search?q=...&searchEngine=...` and `GET /fetch?id=...`. The phone
protocol is unchanged - the client still calls `/v1/search` and `/v1/stream`;
the source is selected on the backend.

```
export SPOTIFY_SOURCE=musicapi
export MUSICAPI_ENGINE=seevn          # direct MP3; gaama returns HLS
export MUSICAPI_HOME_QUERY="top hits"
# Optional: use a compatible deployment instead of the deprecated default.
# export MUSICAPI_BASE=https://your-worker.example.workers.dev
uvicorn app:app --host 0.0.0.0 --port 8000
```

**Status:** the project was deprecated in 2024 and its public worker
currently answers with Cloudflare `error code: 1042` (checked December 2026).
The linked GitHub repository only contains a README, so it cannot be
redeployed from that source. The adapter is ready, but searches return an
empty list until `MUSICAPI_BASE` points at a live compatible deployment.

### Pointing the phone at the backend

Set `server=http://<host>:8000` and `quality=32` in `E:\SPOTIFY.CFG`
(or `C:\SPOTIFY.CFG`), or type the URL in **Settings -> Source / server**.
With `server=demo`, the client uses the offline catalogue instead.

## Device checklist

- Confirm the badge says **DIRECT V36**. If it says **ONLINE V36** or
  **DEMO V36**, clear the source field (hold DEL) and save. If it does not
  say **V36**, the new package was not installed.
- Search `deathnote` (no space) and `death note`: both should list official
  **DEATH NOTE Original Soundtrack** rows, with `Death Note` by Hideki
  Taniuchi first and `L no Theme`, `Kyrie`, `the WORLD (TV Size)` and
  `Light no Theme` in the list. Do not accept Piyush Bhavnani, Aish, Jackey
  Mishra or Geek Music cover rows. `deathnote` recovers via the official
  autocomplete request (no per-query cache was added for it); if the phone
  shows `NETWORK ERROR` before any rows appear, send the Settings lines.
- Search `smellsliketeenpirit`: the official autocomplete recovery should
  retry as `Smells Like Teen Spirit` and list Nirvana's official rows.
  Search `deathote`: it must show **NO OFFICIAL MATCH** and must not show
  Telugu `Dethadi`/`Chukkala Chunni` rows or fall through to Worker covers.
  After that, searching `shape of you` again should still work.
- Search generic/artist queries `arijit singh`, `hindi songs`, `romantic
  songs`, and `linkin park`: each should show its relevant official page
  (multiple rows, not one unrelated song or Worker cover).
- Search exact `in the end` and `billie jean`: both must list the official
  Linkin Park / Michael Jackson rows (live or **OFFICIAL CACHE** if the live
  official request fails). If a live title request fails on the phone, send
  the exact **NETWORK ERROR** subtitle and the **LAST OFFICIAL** /
  `r/t/b/u/k` lines from Settings.
- Open **Discover**: the first two rows must be *Shape of You* — Ed Sheeran
  and *Believer* — Imagine Dragons, followed by the Worker picks. If the
  Worker is offline, those two official rows must remain visible.
- Open **Settings**: **LAST OFFICIAL** must show the official attempt outcome
  (for example `JIO OK 5 ED SHEERAN`, `JIO FAIL GZIP FAIL`, or
  `JIO FAIL TIMEOUT TLS OK`), while **Source / server** shows `TLS OK` or a
  TLS failure. If it shows `JIO OK 0 ROWS REJECTED`, also record the compact
  line below it (`rN tN bN uN kN`): `u > 0` points to URL/decrypt, `b > 0`
  points to metadata filtering. v33 ships its own DES decryptor, so live
  official rows should no longer end at `0 rows` for that reason.
- Search `shape of you` and `believer`: results must show Ed Sheeran and
  Imagine Dragons respectively, never Piyush Bhavnani / Aish. If the official
  HTTPS request fails or returns a rejected catalogue, the result shows
  **OFFICIAL CACHE** with the official AAC stream (pinned in Discover) rather
  than a Worker cover. Check **LAST OFFICIAL** to see why the live official
  request did not supply the result.
- Generic searches still try official HTTPS first, then fall back to the
  plain-HTTP Workers and current Cloudflare IPs/WAP proxy
  (`saavn.sumit.co`), with DES-decrypting for official media URLs. Discover
  normally stays fast because the Hindi picks succeed on the first Worker.
- Search `blinding lights`: when official HTTPS works, The Weeknd results
  load; scroll to the bottom and select **More results...**. If the next
  page adds nothing new (or is short), the More row disappears with
  `NO MORE RESULTS`; otherwise new rows append below the old ones. If the
  live official request fails, v33+ shows **OFFICIAL CACHE** with The Weeknd's
  official recording instead of an empty list. Search `the end of the
  world`: the live page shows the Sienna Spiro/Doomsday result, and
  **More results...** can reveal the higher-play Skeeter Davis version; on
  official failure v33+'s **OFFICIAL CACHE** shows both official versions so
  each can be selected. If a More request fails, the existing rows stay and
  the More row can be selected again to retry that same page.
- Plug in headphones and play a track: audio must come only from the
  headphones (v23+ removed `VM_DEVICE_SPEAKER_BOTH`).
- Search "shape of you": the first row must be Ed Sheeran's studio
  "Shape of You" (original single, not a live/remix or Piyush Bhavnani
  cover). Search "someone like you": `NO OFFICIAL MATCH` is intentional.
- If a load does not populate, note the persistent **NETWORK ERROR** line exactly (for
  example `1/5 CONNECT TIMEOUT`, `5/5 CONNECT TIMEOUT`, `HTTP 429`, or
  `TIMEOUT`) and press RETRY after checking that the phone browser can open
  an HTTP page.
- Open a result and verify the "Direct AAC 96 kbps" label with `quality=32`.
- Play a short track (under 8 minutes) first; confirm the download progress
  screen reaches 100%, then the track plays.
- Open a track, press **2**, and confirm **My Music > Downloads** lists it.
  Reboot the app and confirm the saved song is still there and plays without
  a network connection.
- Lyrics check: search `tum hi ho`, open the official `Tum Hi Ho` result
  (Arijit Singh), and press **3** on Track. Play should start the audio
  download; if you open **3** while it is still downloading, the screen shows
  `WAITING FOR AUDIO` with progress and then loads the lyrics automatically.
  The screen must show wrapped lines, start with `Hum Tere Bin Ab Reh Nahi
  Sakte`, highlight the first line in green, and advance/auto-scroll the
  highlight during playback. Pause with **5** (or left soft key): the green
  highlight must freeze and resume on the same line. Press right soft key
  back to Now Playing: the song must keep playing; press **3** again and it
  must show the same lyrics immediately. Press **0** to stop. Also confirm
  the Track footer includes `3LYR` and Now Playing shows `3LYR 4/6 SKIP`.
- Lyrics negative checks: open `Shape of You` and press **3**: it should
  show `NO LYRICS FOUND` / `Official lyrics missing` (the official endpoint
  has no lyrics for it), not an error or another song's lyrics. If you see
  `NETWORK ERROR` with a reason, note the title and subtitle. A track whose
  official lyrics are Devanagari-only should show `Non-Latin lyrics
  unsupported` rather than garbled letters.
- Test a long track and confirm it falls back to 48 kbps instead of exceeding
  the 6 MB cap.
- Demo mode should play 44.1 kHz MP3 clips without any PCM/E101 error. This
  tests the native `vm_audio_play_bytes()` path independently of the network.
- If direct AAC playback fails, run the files in `AUDIO-TESTS-V2` and note
  which container/codec plays. The app also has an automatic MP4-to-ADTS
  extraction fallback, but it can only help if the native AAC decoder works.
- If direct playback still fails on a particular firmware, switch to backend
  mode with `quality=32` for 32 kbps mono MP3.
- The direct search host is a third-party service. If it is unreachable or
  Cloudflare-rate-limited, `demo` mode still works offline.

## Credits and third-party notices

- **BearSSL** (TLS 1.2 engine and X.509/trust-anchor support) is by Thomas
  Pornin; its MIT-style license is included at the top of
  `src/include/bearssl.h`. The embedded engine/headers live under
  `src/include/bearssl*`; trust anchors are generated by
  `tools/build_certs.py`.
- **JioSaavn** search, media and lyrics endpoints are used unofficially for
  personal use. Audio and lyrics remain the property of their respective
  rights holders; this project is not affiliated with or endorsed by
  JioSaavn or Spotify.
- The optional backend's MusicAPI adapter follows the interface documented by
  the community project `mohd-baquir-qureshi/music-api` (upstream currently
  offline).
- **Nokia / MediaTek MRE** are trademarks of their respective owners. This is
  an independent, unofficial client and is not affiliated with or endorsed
  by Nokia or MediaTek.
