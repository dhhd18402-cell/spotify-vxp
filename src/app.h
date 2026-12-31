/* Spotify-inspired MRE music client - shared model. */
#ifndef APP_H
#define APP_H

#define MAX_TRACKS      48
#define MAX_FAVS        16
#define MAX_RECENT      8
#define MAX_DOWNLOADS   8
#define MAX_ROWS        24

#define TRACK_ID_LEN    24
#define TRACK_TITLE_LEN 42
#define TRACK_ARTIST_LEN 34
#define TRACK_URL_LEN   192
#define DOWNLOAD_PATH_LEN 40

typedef struct {
    char id[TRACK_ID_LEN];
    char title[TRACK_TITLE_LEN];
    char artist[TRACK_ARTIST_LEN];
    unsigned short duration;
    unsigned int plays;      /* search popularity, 0 if unknown */
    unsigned char demo;      /* 1 = embedded demo audio */
    unsigned char audio;     /* demo audio index */
    unsigned char format;    /* 0 = mp3, 1 = wav, 2 = m4a/aac */
    char url[TRACK_URL_LEN]; /* direct-source audio URL; empty for server/demo */
} Track;

typedef struct {
    char id[TRACK_ID_LEN];
    char title[TRACK_TITLE_LEN];
    char artist[TRACK_ARTIST_LEN];
    unsigned short duration;
    unsigned char format;
} SavedTrack;

typedef struct {
    char id[TRACK_ID_LEN];
    char title[TRACK_TITLE_LEN];
} Playlist;

typedef struct {
    char id[TRACK_ID_LEN];
    char title[TRACK_TITLE_LEN];
    char artist[TRACK_ARTIST_LEN];
    unsigned short duration;
    unsigned char format;
    char path[DOWNLOAD_PATH_LEN];
    unsigned int size;
} Download;

typedef struct {
    char server[96];
    unsigned char quality;   /* 16, 24 or 32 */
} Config;

extern Config g_cfg;

/* config.c */
void config_load(void);
void config_save(void);

/* demo.c */
int demo_track_count(void);
const Track *demo_track(int index);
int demo_search(const char *query, Track *out, int max);
int demo_playlist(const char *id, Track *out, int max);
int demo_mp3_data(int index, const unsigned char **data, unsigned int *len);
int mp4_extract_aac(const char *src, const char *dst);
int mp4_stream_open(const char *src);
void mp4_stream_close(void);
int mp4_stream_is_open(void);
int mp4_stream_done(void);
unsigned int mp4_stream_frames_ms(unsigned int frames);
unsigned int mp4_stream_available_ms(void);
int mp4_stream_extract(unsigned char *dst, unsigned int max_bytes,
                       unsigned int *out_bytes, unsigned int *out_frames);
void mp4_stream_rewind(unsigned int frames);

/* audio.c */
void audio_init(void);
void audio_cleanup(void);
void audio_delete_temp_files(void);
int audio_play_track(const Track *t);
int audio_play_file(const char *path, int format);
int audio_play_aac_chunk(void *data, unsigned int len, int base_ms,
                         int dur_ms);
int audio_toggle_pause(void);
void audio_stop(void);
int audio_is_playing(void);
int audio_is_paused(void);
int audio_time_ms(void);
int audio_duration_ms(void);
void audio_set_duration_ms(int ms);
int audio_write_demo(int index, char *path, int path_size);
const char *audio_last_path(void);
int audio_last_error(void);
int audio_last_rc(void);
int audio_take_ended(void);

/* api.c */
typedef void (*api_json_cb)(int ok, const char *body);
typedef void (*api_audio_cb)(int ok, const char *path, int bytes);

void api_init(void);
void api_cleanup(void);
int api_get(const char *path, api_json_cb cb);
int api_get_ex(const char *path, api_json_cb cb, int gzip);
int api_download(const char *path, const char *ext, api_audio_cb cb);
int api_download_to(const char *url, const char *name, api_audio_cb cb);
void api_cancel(void);
int api_busy(void);
int api_bytes(void);
int api_total_bytes(void);
int api_is_download(void);
const char *api_audio_path(void);
const char *api_last_audio_path(void);
int api_audio_live(void);
int api_audio_sync(void);
int api_audio_read_at(unsigned int off, void *buf, unsigned int len);
const char *api_error(void);
const char *api_https_status(void);
int api_decrypt_media_url(const char *enc_url, char *out, int out_size);

/* json.c */
int json_get_string(const char *obj, const char *key, char *out, int max);
int json_get_int(const char *obj, const char *key, int *out);
const char *json_find_array(const char *body, const char *key);
const char *json_next_object(const char *p, char *buf, int max);

/* main.c */
void app_redraw(void);
void app_tick(void);



/* PocketBot API */
int api_get_recommendations(const char *seed_track, const char *seed_artist, int limit, api_json_cb cb);
int api_get_next_song(const char *seed_track_id, const char *seed_artist, api_json_cb cb);

#endif
