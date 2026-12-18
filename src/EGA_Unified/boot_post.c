#include "boot_post.h"
#include "player_text.h"

#include <string.h>

/*
 * EGA Unified boot POST implementation.
 *
 * Geometry, do not exceed it:
 *   canvas is 350 rows, glyph height 16, first baseline offset 10.
 *   A line n occupies rows 10+16n .. 10+16n+15, so n must stay <= 20.
 *   21 lines exactly fill the canvas; a 22nd triggers
 *   player_post_scroll_if_needed() and eats the top of the screen.
 *
 * Line width: x starts at 10, glyph width 8, canvas 320 px -> 38 chars max.
 *
 * This file must NOT contain:
 *   - TIM4 ISR
 *   - main()
 *   - terminal parser
 *   - media / FatFS / SDIO / SPI Flash code
 *   - audio code
 *   - button code
 */

#define BOOT_CANVAS_H      350
#define BOOT_CANVAS_BYTES  40

void boot_post_run(uint8_t (*canvas)[40])
{
    if (canvas == 0)
    {
        return;
    }

    memset(canvas, 0, (size_t)BOOT_CANVAS_H * BOOT_CANVAS_BYTES);

    int msg_y = 0;

    /* 0..2 */
    player_print_post_line(canvas, "ROM BIOS V1.04 FOR CORTEX M4", 0u, &msg_y);
    player_print_post_line(canvas, "COPYLEFT N1CK@Z0T 2026", 0u, &msg_y);
    player_print_post_line(canvas, "411 R1GH7S PWN3D", 0u, &msg_y);
    player_print_post_line(canvas, " ", 0u, &msg_y);

    /* 4..6 */
    player_print_post_line(canvas, "EGA UNIFIED V3.2", 0u, &msg_y);
    player_print_post_line(canvas, "KERNEL USB CDC SD FLASH", 0u, &msg_y);
    player_print_post_line(canvas, "MODE PA1 LOW MENU HIGH TERM", 0u, &msg_y);
    player_print_post_line(canvas, " ", 0u, &msg_y);

    /* 8..9  timings merged: three lines did not fit the budget */
    player_print_post_line(canvas, "TIMING NOP 10  LINE 45.77 US", 0u, &msg_y);
    player_print_post_line(canvas, "HSYNC 34.5  VIDEO 30.8  GUARD 3.7", 0u, &msg_y);
    player_print_post_line(canvas, " ", 0u, &msg_y);

    /* 11..14 */
    player_print_post_line(canvas, "VIDEO PB6 HSYNC PB7 VSYNC PB8", 0u, &msg_y);
    player_print_post_line(canvas, "AUDIO I2S2 PB12 PB13 PB15", 0u, &msg_y);
    player_print_post_line(canvas, "FLASH SPI1 PB3 PB4 PB5 CS PA15", 0u, &msg_y);
    player_print_post_line(canvas, "SDIO PC8-PC11 PC12 PD2 4BIT", 0u, &msg_y);
    player_print_post_line(canvas, " ", 0u, &msg_y);

    /* 16..20  last line index 20 -> rows 330..345, inside 350 */
    player_print_post_line(canvas, "INT FLASH 512 KB OK", 0u, &msg_y);
    player_print_post_line(canvas, "BASE RAM 128 KB OK", 0u, &msg_y);
    player_print_post_line(canvas, "KEYBOARD CONTROLLER NOT FOUND", 0u, &msg_y);
    player_print_post_line(canvas, "INITIALIZING MEDIA", 0u, &msg_y);
    player_print_post_line(canvas, "SELECT SOURCE WITH PA0", 0u, &msg_y);
}