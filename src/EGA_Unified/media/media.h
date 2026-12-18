
//media.h
#ifndef MEDIA_H
#define MEDIA_H

#include <stdint.h>

typedef enum
{
    MEDIA_NONE = 0,
    MEDIA_SD,
    MEDIA_FLASH
} media_source_t;

typedef struct
{
    char name[16];
    uint32_t size;
} media_file_t;

#define MEDIA_MAX_FILES 16

media_source_t media_init(void);

int media_scan(media_file_t *files, int max_files);

int media_open(int index);

void media_close(void);

int media_read_at(uint32_t offset, void *buf, uint32_t len);

int media_audio_seek(uint32_t offset);

int media_audio_read(void *buf, uint32_t len);

media_source_t media_get_source(void);

const char* media_get_filename(void);

media_source_t media_try_sd_reconnect(void);

void media_switch_to_flash(void);

media_source_t media_force_sd_reinit(void);

#endif