#ifndef PLAYER_TEXT_H
#define PLAYER_TEXT_H

#include <stdint.h>

/*
 * Canvas-based player text API.
 *
 * canvas is a 350x40 byte framebuffer, same format as USB_Monitor frames:
 *   canvas[line][column] = byte, each bit is one horizontal pixel.
 *
 * This module is intended for BIOS/POST/menu/stats text.
 * It is NOT the USB terminal renderer.
 * Terminal remains canonical in term_text.c.
 */

void player_draw_text(uint8_t (*canvas)[40],
                      const char *s,
                      int x,
                      int y,
                      int double_size);

void player_print_post_line(uint8_t (*canvas)[40],
                            const char *s,
                            uint32_t delay_ticks,
                            int *msg_y);

void player_post_update_last(uint8_t (*canvas)[40],
                             const char *s,
                             int *msg_y);

#endif
