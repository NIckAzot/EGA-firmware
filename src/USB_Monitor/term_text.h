#ifndef TERM_TEXT_H
#define TERM_TEXT_H

#include <stdint.h>

#define TERM_COLS        40
#define TERM_MAX_ROWS    44
#define TERM_FB_H        350
#define TERM_VSYNC_START 350

/* T1: text-mode framebuffer + screen state. Compiled, NOT wired to output.
   term_fb is separate from frame_a/b/c (which the TIM4 ISR draws). */
extern uint8_t term_fb[TERM_FB_H][TERM_COLS];
extern uint8_t screen[TERM_MAX_ROWS][TERM_COLS];
extern uint8_t screen_invert[TERM_MAX_ROWS][TERM_COLS];
extern volatile uint8_t need_redraw;
extern volatile uint8_t cursor_col;
extern volatile uint8_t cursor_row;
extern uint8_t cursor_on;
extern uint8_t cell_h;
extern uint8_t rows;
extern uint8_t glyph_off;
extern uint8_t use14;

void blit_cell(uint8_t col, uint8_t row, uint8_t invert);
void redraw_all(void);
void clear_screen(void);
void scroll_up(void);
void newline(void);
void put_char(uint8_t ch);
void print_str(const char* s);
void print_str_inverted(const char* s);
void cursor_to(int r, int c);
void set_mode(uint8_t large);
void test_pattern(void);
void term_in(char ch_in);

#endif