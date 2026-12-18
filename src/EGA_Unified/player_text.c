#include "player_text.h"

#include <stdint.h>
#include <string.h>
#include <stm32f4xx.h>

/*
 * Canvas-based player text implementation.
 *
 * Extracted/adapted from SD_player BIOS text renderer.
 *
 * Important boundaries:
 *   - This module does NOT contain terminal logic.
 *   - This module does NOT contain TIM4 ISR.
 *   - This module does NOT contain main().
 *   - This module does NOT depend on global frame_buf.
 *   - All drawing is performed into a caller-provided 350x40 canvas.
 *
 * Do not include "fonts.h" here.
 *
 * Reason:
 *   PlatformIO LDF may resolve the bare header name "fonts.h" to an external
 *   library header that declares Font16, not the USB_Monitor/fonts.h header
 *   that declares lowercase font16.
 *
 * The required font table is defined in:
 *   src/USB_Monitor/fonts.c
 *
 * We declare it directly here to avoid header-name collisions.
 */
extern const uint8_t font16[41][16];

#define PLAYER_CANVAS_BYTES       40
#define PLAYER_CANVAS_BITS        320
#define PLAYER_CANVAS_H           350

/*
 * POST line budget, derived from canvas geometry:
 *   line n occupies rows 10+16n .. 10+16n+15, canvas is 350 rows,
 *   so the last fully visible index is 20, i.e. 21 lines.
 *   Scroll must start only AFTER those 21 lines. The old value 13 came
 *   from a 240-row layout and silently ate the first 8 lines of POST.
 */
#define PLAYER_POST_SCROLL_AFTER  21

static int player_get_font_idx(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'Z') return 10 + (c - 'A');
    if (c >= 'a' && c <= 'z') return 10 + (c - 'a');
    if (c == ':') return 36;
    if (c == '.') return 37;
    if (c == '+') return 38;
    if (c == '@') return 39;
    if (c == '>') return 40;
    return -1;
}

static void player_draw_text_impl(uint8_t (*canvas)[PLAYER_CANVAS_BYTES],
                                  const char *s,
                                  int x,
                                  int y,
                                  int double_size)
{
    if (canvas == 0 || s == 0)
    {
        return;
    }

    int pos = x;

    while (*s)
    {
        char c = *s;
        int idx = player_get_font_idx(c);

        if (idx >= 0)
        {
            for (int r = 0; r < 16; r++)
            {
                uint8_t ln = font16[idx][r];

                for (int col = 0; col < 8; col++)
                {
                    if (ln & (1 << (7 - col)))
                    {
                        if (double_size)
                        {
                            int base_x = pos + col * 2;
                            int base_y = y + r * 2;

                            for (int dy = 0; dy < 2; dy++)
                            {
                                for (int dx = 0; dx < 2; dx++)
                                {
                                    int px = base_x + dx;
                                    int py = base_y + dy;

                                    if (px >= 0 && px < PLAYER_CANVAS_BITS &&
                                        py >= 0 && py < PLAYER_CANVAS_H)
                                    {
                                        canvas[py][px / 8] |= (uint8_t)(1 << (7 - (px % 8)));
                                    }
                                }
                            }
                        }
                        else
                        {
                            int px = pos + col;
                            int py = y + r;

                            if (px >= 0 && px < PLAYER_CANVAS_BITS &&
                                py >= 0 && py < PLAYER_CANVAS_H)
                            {
                                canvas[py][px / 8] |= (uint8_t)(1 << (7 - (px % 8)));
                            }
                        }
                    }
                }
            }
        }

        pos += double_size ? 18 : 8;
        s++;
    }
}

void player_draw_text(uint8_t (*canvas)[40],
                      const char *s,
                      int x,
                      int y,
                      int double_size)
{
    player_draw_text_impl(canvas, s, x, y, double_size);
}

static void player_post_clear_line(uint8_t (*canvas)[PLAYER_CANVAS_BYTES],
                                   int line)
{
    if (canvas == 0 || line < 0)
    {
        return;
    }

    int y = 10 + line * 16;

    for (int r = 0; r < 16; r++)
    {
        int py = y + r;

        if (py >= 0 && py < PLAYER_CANVAS_H)
        {
            memset(canvas[py], 0, PLAYER_CANVAS_BYTES);
        }
    }
}

static void player_post_scroll_if_needed(uint8_t (*canvas)[PLAYER_CANVAS_BYTES],
                                         int *msg_y)
{
    if (canvas == 0 || msg_y == 0)
    {
        return;
    }

    while (*msg_y >= PLAYER_POST_SCROLL_AFTER)
    {
        memmove(&canvas[0][0],
                &canvas[16][0],
                (size_t)(PLAYER_CANVAS_H - 16) * PLAYER_CANVAS_BYTES);

        memset(&canvas[PLAYER_CANVAS_H - 16][0],
               0,
               (size_t)16 * PLAYER_CANVAS_BYTES);

        (*msg_y)--;
    }
}

void player_print_post_line(uint8_t (*canvas)[40],
                            const char *s,
                            uint32_t delay_ticks,
                            int *msg_y)
{
    if (canvas == 0 || msg_y == 0)
    {
        return;
    }

    player_post_scroll_if_needed(canvas, msg_y);
    player_post_clear_line(canvas, *msg_y);

    player_draw_text_impl(canvas, s, 10, 10 + (*msg_y) * 16, 0);

    (*msg_y)++;

    /*
     * Original SD_player POST used a volatile busy-loop and refreshed IWDG.
     * Keep the same style for now. Later boot_post can be made non-blocking
     * if needed.
     */
    for (volatile uint32_t j = 0; j < delay_ticks; j++)
    {
        IWDG->KR = 0xAAAAu;
    }
}

void player_post_update_last(uint8_t (*canvas)[40],
                             const char *s,
                             int *msg_y)
{
    if (canvas == 0 || msg_y == 0)
    {
        return;
    }

    if (*msg_y > 0)
    {
        (*msg_y)--;

        player_post_clear_line(canvas, *msg_y);
        player_draw_text_impl(canvas, s, 10, 10 + (*msg_y) * 16, 0);

        (*msg_y)++;
    }
}
