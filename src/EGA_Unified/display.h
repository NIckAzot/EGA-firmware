#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdint.h>

#define DISPLAY_COLS 40

/*
 * Display publish contract.
 *
 * Every producer (USB packets, SD player, Flash player, PROG FLASH status)
 * must obey these rules:
 *
 *   1. Never draw into the buffer currently scanned out by TIM4.
 *   2. Obtain a back buffer with display_acquire_back().
 *   3. Render into it, then queue it with display_publish().
 *      display_publish only QUEUES: it sets write_buf and usb_frame_ready.
 *      The producer must live in the main-loop context, because the handoff
 *      needs pending_buf to be free and only the loop can wait for that.
 *      Do not spin on IWDG->KR while waiting: that is APB1 traffic and it
 *      delays TIM4 entry, shifting whole lines.
 *   4. The actual handoff to scanout happens only during vertical blank
 *      and is performed by the main loop, not by the producer.
 *   5. The back buffer never aliases the front or the pending buffer.
 *   6. During active raster the CPU must idle (__WFI). Heavy work belongs
 *      in vertical blank or must be budgeted, like TERM_RX_BUDGET_PER_BLANK.
 *
 * Typical producer loop:
 *
 *   uint8_t (*buf)[40] = display_acquire_back();
 *   render_frame(buf);
 *   display_publish(buf);
 *
 * On media read errors the producer must not hang or blank the screen:
 * return to APP_MODE_SOURCE_MENU with a status message and let the menu
 * redraw in blanking. Flash must remain selectable when SD fails.
 */

/* Returns a buffer that is safe to draw into (never front or pending). */
uint8_t (*display_acquire_back(void))[DISPLAY_COLS];

/* Returns the current front buffer (read-only, safe during raster). */
const uint8_t (*display_get_front(void))[DISPLAY_COLS];

/* Queues a completed frame for publication during vertical blank. */
void display_publish(uint8_t (*buf)[DISPLAY_COLS]);

#endif