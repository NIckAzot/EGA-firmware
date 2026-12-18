#ifndef MEDIA_BACKENDS_H
#define MEDIA_BACKENDS_H

#include "media.h"

// ============================================================================
// SD backend
// ============================================================================
media_source_t media_sd_reset_and_init(void);
media_source_t media_sd_init(void);
int media_sd_scan(media_file_t *files, int max_files);
int media_sd_open(int index);
void media_sd_close(void);

int media_sd_read_at(uint32_t offset, void *buf, uint32_t len);

int media_sd_audio_seek(uint32_t offset);
int media_sd_audio_read(void *buf, uint32_t len);

const char* media_sd_get_filename(void);

// ============================================================================
// SPI Flash backend
// ============================================================================

media_source_t media_flash_init(void);
int media_flash_scan(media_file_t *files, int max_files);
int media_flash_open(int index);
void media_flash_close(void);

int media_flash_read_at(uint32_t offset, void *buf, uint32_t len);

int media_flash_audio_seek(uint32_t offset);
int media_flash_audio_read(void *buf, uint32_t len);

const char* media_flash_get_filename(void);
// ============================================================================
// Dispatcher helper for manual rescan
// ============================================================================
media_source_t media_force_sd_reinit(void);
#endif