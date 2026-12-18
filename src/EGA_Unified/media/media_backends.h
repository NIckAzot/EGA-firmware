
//media_backends.h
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

/* Raw service primitives for PROG_FLASH. Do not require an open file. */
uint32_t media_flash_jedec_id(void);
int media_flash_erase_sector(uint32_t addr);
int media_flash_write_page(uint32_t addr, const uint8_t *data, uint32_t len);
int media_flash_read_raw(uint32_t addr, uint8_t *buf, uint32_t len);

/* Step-by-step erase diagnostics. */
uint8_t media_flash_read_status(void);
void media_flash_wren_raw(void);
void media_flash_erase_raw(uint32_t addr);
int media_flash_wait_ready_public(void);
const uint8_t *media_flash_get_erase_dbg(void);
// ============================================================================
// Dispatcher helper for manual rescan
// ============================================================================
media_source_t media_force_sd_reinit(void);
#endif