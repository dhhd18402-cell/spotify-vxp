#ifndef HOST_API_H
#define HOST_API_H

#include "vmsys.h"

void sim_sysevt(VMINT msg, VMINT param);
void sim_key(VMINT event, VMINT key);
void sim_tick(void);
void sim_tick_ms(int ms);
void sim_write_bmp(const char *path);
void sim_http_json(const char *body);
void sim_http_status(int code, const char *body);
void sim_http_stream(const void *body, int len);
void sim_http_throttle(int bytes_per_tick);
int sim_http_pending(void);
void sim_audio_advance(int ms);
void sim_audio_end(void);
void sim_audio_auto_end(int on);
void sim_audio_reset_counts(void);
int sim_aac_chunks(void);
int sim_file_plays(void);
int sim_request_has(const char *text);
int sim_audio_playing_now(void);
int sim_exit_called(void);

#ifdef HOST_SIM
int sim_app_list_count(void);
int sim_app_list_more(void);
int sim_app_direct_page(void);
const char *sim_app_status(void);
const char *sim_app_track_title(int index);
const char *sim_app_track_artist(int index);
const char *sim_app_track_url(int index);
int sim_app_lyrics_state(void);
int sim_app_lyrics_count(void);
int sim_app_lyrics_rows(void);
int sim_app_lyrics_active(void);
int sim_app_lyrics_gap(int index);
int sim_app_lyrics_parse_test(const char *body);
const char *sim_app_lyrics_line(int index);
const char *sim_app_lyrics_title(void);
const char *sim_app_lyrics_error(void);
const char *sim_app_current_id(void);
#endif

#endif
