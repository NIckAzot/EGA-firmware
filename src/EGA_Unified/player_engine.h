#ifndef PLAYER_ENGINE_H
#define PLAYER_ENGINE_H

#include "media.h"
#include <stdint.h>

#define PLAYER_ENGINE_OK        0
#define PLAYER_ENGINE_EOF       1
#define PLAYER_ENGINE_ERROR    -1
#define PLAYER_ENGINE_BUSY     -2

/*
 * Open a media file. file_size is needed for robust PCM width detection.
 */
int player_engine_open(media_source_t source, int file_index, uint32_t file_size);

void player_engine_close(void);

/*
 * Service audio + decode/publish the next video frame.
 * Call from the playback loop.
 */
int player_engine_service(void);

int player_engine_is_open(void);
int player_engine_failed(void);
int player_engine_finished(void);
const char *player_engine_error(void);

/* Pause: audio goes silent, video freezes, audio clock keeps running. */
void player_engine_set_pause(int on);
int  player_engine_is_paused(void);

/* Diagnostics, cumulative for the session. */
uint32_t player_engine_get_max_frame_bytes(void);
uint32_t player_engine_get_decode_max_us(void);
uint32_t player_engine_get_audio_overrun(void);
uint32_t player_engine_get_truncated(void);

/*
 * 16 KB scratch, idle while the engine is closed.
 * PROG_FLASH reuses it as a sector buffer so no extra RAM is needed.
 * ONLY valid when player_engine_is_open() == 0.
 */
uint8_t *player_engine_get_scratch(void);

#endif