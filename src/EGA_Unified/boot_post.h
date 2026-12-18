#ifndef BOOT_POST_H
#define BOOT_POST_H

#include <stdint.h>

/*
 * EGA Unified boot POST.
 *
 * This module draws BIOS-like POST text into a caller-provided 350x40 canvas.
 * It uses player_text.c and must NOT touch term_text.c terminal state.
 *
 * Canvas format:
 *   canvas[line][column] = byte
 *   each bit is one horizontal pixel
 *   350 lines, 40 bytes per line, 320 pixels per line
 */

void boot_post_run(uint8_t (*canvas)[40]);

#endif
