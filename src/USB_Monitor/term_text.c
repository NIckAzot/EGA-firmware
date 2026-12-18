#include "term_text.h"
#include "fonts.h"
#include "stm32f4xx_hal.h"
#include <string.h>

/* T1: read-only link to the raster line counter owned by main.c.
   Used only by clear_screen/scroll_up VSYNC waits; never modified here. */
extern volatile uint16_t current_line;

uint8_t term_fb[TERM_FB_H][TERM_COLS] __attribute__((section(".ccmram"), aligned(4)));
uint8_t screen[TERM_MAX_ROWS][TERM_COLS];
uint8_t screen_invert[TERM_MAX_ROWS][TERM_COLS];
volatile uint8_t need_redraw = 0;
volatile uint8_t cursor_col = 0;
volatile uint8_t cursor_row = 0;
uint8_t cursor_on = 0;
uint8_t cell_h = 14;
uint8_t rows = 25;
uint8_t glyph_off = 3;
uint8_t use14 = 0;

void blit_cell(uint8_t col, uint8_t row, uint8_t invert) {
    if (col >= TERM_COLS || row >= rows) return;
    if ((row * cell_h + cell_h) > TERM_FB_H) return;
    uint8_t code = screen[row][col];
    uint8_t inv = screen_invert[row][col] || invert;
    int glyph_offset = glyph_off;
    for (int r = 0; r < cell_h; r++) {
        uint8_t g = 0;
        int gr = r - glyph_offset;
        if (!use14) {
            if (code < 128) {
                if (gr >= 0 && gr < 8) g = font[code - 32][gr];
            } else {
                uint8_t idx = code - 0x80;
                if (idx < 66 && gr >= 0 && gr < 8) g = font_cyr_8x8[idx][gr];
            }
        } else {
            if (code < 128) {
                if (gr >= 0 && gr < 16) g = font_bios_8x16[code - 32][gr];
            } else {
                uint8_t idx = code - 0x80;
                if (idx < 66 && gr >= 0 && gr < 16) g = font_cyr_8x16[idx][gr];
            }
        }
        if (inv) g = ~g;
        term_fb[row * cell_h + r][col] = g;
    }
}

void redraw_all(void) { need_redraw = 1; }

void clear_screen(void) {
    while (current_line < TERM_VSYNC_START) { IWDG->KR = 0xAAAA; }
    memset(term_fb, 0, sizeof(term_fb));
    memset(screen_invert, 0, sizeof(screen_invert));
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < TERM_COLS; c++) screen[r][c] = ' ';
    cursor_col = 0; cursor_row = 0;
}

void scroll_up(void) {
    while (current_line < TERM_VSYNC_START) { IWDG->KR = 0xAAAA; }
    if (cursor_on) { blit_cell(cursor_col, cursor_row, 0); }
    memmove(&term_fb[0][0], &term_fb[cell_h][0], (TERM_FB_H-cell_h)*TERM_COLS);
    memset(&term_fb[TERM_FB_H-cell_h][0], 0, cell_h*TERM_COLS);
    memmove(&screen[0][0], &screen[1][0], (rows-1)*TERM_COLS);
    memmove(&screen_invert[0][0], &screen_invert[1][0], (rows-1)*TERM_COLS);
    for (int c = 0; c < TERM_COLS; c++) screen[rows-1][c] = ' ';
    memset(&screen_invert[rows-1][0], 0, TERM_COLS);
    cursor_row = rows - 1;
    if (cursor_on) { blit_cell(cursor_col, cursor_row, cursor_on); }
}

void newline(void) { cursor_col = 0; cursor_row++; if (cursor_row >= rows) { scroll_up(); } }

void put_char(uint8_t ch) {
    blit_cell(cursor_col, cursor_row, 0);
    if (ch == '\r') { newline(); }
    else if (ch == '\n') { }
    else if (ch == '\b' || ch == 127) {
        if (cursor_col > 0) cursor_col--;
        else if (cursor_row > 0) { cursor_row--; cursor_col = TERM_COLS-1; }
        screen[cursor_row][cursor_col] = ' ';
        blit_cell(cursor_col, cursor_row, 0);
    } else if (ch == '\f') clear_screen();
    else if (ch == '\t') {
        do { screen[cursor_row][cursor_col]=' '; blit_cell(cursor_col,cursor_row,0);
             cursor_col++; if (cursor_col>=TERM_COLS) newline(); } while (cursor_col % 8);
    } else if ((ch >= 32 && ch < 127) || ch >= 0x80) {
        screen[cursor_row][cursor_col] = ch;
        screen_invert[cursor_row][cursor_col] = 0;
        blit_cell(cursor_col, cursor_row, 0);
        cursor_col++; if (cursor_col >= TERM_COLS) newline();
    }
    blit_cell(cursor_col, cursor_row, cursor_on);
}

void print_str(const char* s) { while(*s) put_char((uint8_t)*s++); }

void print_str_inverted(const char* s) {
    while (*s) {
        uint8_t ch = (uint8_t)*s++;
        if (ch == '\r') { cursor_col = 0; }
        else if (ch == '\n') { newline(); }
        else if ((ch >= 32 && ch < 127) || ch >= 0x80) {
            screen[cursor_row][cursor_col] = ch;
            screen_invert[cursor_row][cursor_col] = 1;
            blit_cell(cursor_col, cursor_row, 0);
            cursor_col++; if (cursor_col >= TERM_COLS) newline();
        }
    }
}

void cursor_to(int r, int c) {
    if (r < 0) r = 0;
    if (r >= rows) r = rows - 1;
    if (c < 0) c = 0;
    if (c >= TERM_COLS) c = TERM_COLS - 1;

    blit_cell(cursor_col, cursor_row, 0);
    cursor_row = r;
    cursor_col = c;
    blit_cell(cursor_col, cursor_row, cursor_on);
}

void set_mode(uint8_t large) {
    if (large) { use14=1; cell_h=16; rows=21; glyph_off=0; }
    else       { use14=0; cell_h=8;  rows=43; glyph_off=0; }
    clear_screen();
    print_str(large ? "== MODE M: 8x16, 21 rows (1:1) ==\r\n> "
                    : "== MODE E: 8x8, 43 rows (1:1) ==\r\n> ");
    redraw_all();
}

void test_pattern(void) {
    clear_screen();
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < TERM_COLS; c++) {
            screen[r][c] = (r%2==0)?'I':((c%2)?'-':'I');
            blit_cell(c, r, 0);
        }
    cursor_col=0; cursor_row=0; redraw_all();
}

/* ANSI parser states (verbatim from SD_player.c) */
enum { ST_NORM, ST_ESC, ST_CSI };
static uint8_t st = ST_NORM;
static uint8_t params[4] = {0};
static uint8_t nparams = 0;
static uint8_t have_prm = 0;
static uint8_t utf_lead = 0;

void term_in(char ch_in) {
    uint8_t ch = (uint8_t)ch_in;
    if (st == ST_NORM) {
        if (utf_lead) {
            uint16_t cp = ((uint16_t)(utf_lead & 0x1F) << 6) | (ch & 0x3F);
            utf_lead = 0;
            int idx = -1;
            if (cp>=0x410 && cp<=0x42F) idx = cp-0x410;
            else if (cp>=0x430 && cp<=0x44F) idx = 32+(cp-0x430);
            else if (cp==0x401) idx = 64;
            else if (cp==0x451) idx = 65;
            if (idx >= 0) put_char(0x80 | idx);
            return;
        }
        if (ch == 0xD0 || ch == 0xD1) { utf_lead = ch; return; }
        if (ch == 0x1B) { st = ST_ESC; return; }
        if (ch == 0x0C) { clear_screen(); redraw_all(); return; }
        if (ch == 0x04) { set_mode(0); return; }
        if (ch == 0x02) { set_mode(1); return; }
        if (ch == 0x15) { for(int c=cursor_col;c<TERM_COLS;c++){screen[cursor_row][c]=' ';blit_cell(c,cursor_row,0);} return; }
        if (ch == 0x14) { test_pattern(); return; }
        if (ch == 0x17) { memset(term_fb, 0xFF, sizeof(term_fb)); return; }
        /* T2: no UART echo; CDC raw input is handled by main.c. */
        put_char(ch);
        if (ch == '\r') print_str(" >  ");
    } else if (st == ST_ESC) {
        if (ch=='['){ st=ST_CSI; params[0]=params[1]=params[2]=params[3]=0; nparams=0; have_prm=0; return; }
        if (ch=='A') cursor_to(cursor_row-1,cursor_col);
        else if (ch=='B') cursor_to(cursor_row+1,cursor_col);
        else if (ch=='C') cursor_to(cursor_row,cursor_col+1);
        else if (ch=='D') cursor_to(cursor_row,cursor_col-1);
        st=ST_NORM;
    } else {
        if (ch >='0' && ch <='9'){ params[nparams]=params[nparams]*10+(ch-'0'); have_prm=1; return; }
        if (ch==';'){ if(nparams <3){ nparams++; params[nparams]=0; } return; }
        int n = (have_prm && params[0] >0) ? params[0] : 1;
        switch(ch){
            case 'A': cursor_to(cursor_row-n,cursor_col); break;
            case 'B': cursor_to(cursor_row+n,cursor_col); break;
            case 'C': cursor_to(cursor_row,cursor_col+n); break;
            case 'D': cursor_to(cursor_row,cursor_col-n); break;
            case 'H': case 'f': {
                int r = (have_prm && params[0] >0) ? params[0]-1 : 0;
                int c = (nparams >=1 && params[1] >0) ? params[1]-1 : 0;
                cursor_to(r, c); break;
            }
            case 'J': {
                int cr = cursor_row, cc = cursor_col;
                int jmode = (have_prm && params[0] <= 2) ? params[0] : 0;
                if (jmode == 2) { clear_screen(); redraw_all(); }
                else if (jmode == 1) {
                    for (int r = 0; r < cr; r++) for (int c = 0; c < TERM_COLS; c++) { screen[r][c]=' '; screen_invert[r][c]=0; blit_cell(c,r,0); }
                    for (int c = 0; c <= cc; c++) { screen[cr][c]=' '; screen_invert[cr][c]=0; blit_cell(c,cr,0); }
                } else {
                    for (int c = cc; c < TERM_COLS; c++) { screen[cr][c]=' '; screen_invert[cr][c]=0; blit_cell(c,cr,0); }
                    for (int r = cr+1; r < rows; r++) for (int c = 0; c < TERM_COLS; c++) { screen[r][c]=' '; screen_invert[r][c]=0; blit_cell(c,r,0); }
                } break;
            }
            case 'K': {
                int cr = cursor_row, cc = cursor_col;
                int kmode = (have_prm && params[0] <= 2) ? params[0] : 0;
                if (kmode == 2) { for (int c = 0; c < TERM_COLS; c++) { screen[cr][c]=' '; screen_invert[cr][c]=0; blit_cell(c,cr,0); } }
                else if (kmode == 1) { for (int c = 0; c <= cc; c++) { screen[cr][c]=' '; screen_invert[cr][c]=0; blit_cell(c,cr,0); } }
                else { for (int c = cc; c < TERM_COLS; c++) { screen[cr][c]=' '; screen_invert[cr][c]=0; blit_cell(c,cr,0); } }
                break;
            }
        }
        st=ST_NORM; nparams=0; have_prm=0; params[0]=params[1]=params[2]=params[3]=0;
    }
}