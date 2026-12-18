
// SD_player.c
// ============================================================================
// ФАЙЛ: SD_player.c
// ОПИСАНИЕ: Плеер Bad Apple!! + Терминал. Чтение с SD-карты через FatFS/SDIO.
// ============================================================================
#include "stm32f4xx.h"
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include "fonts.h"
#include "media.h"
#include "button.h"
#define PIN_VIDEO       8
#define PIN_VSYNC       7
#define PIN_HSYNC       6
#define PIN_MODE        1

#define MODE_PLAYER     0
#define MODE_TERMINAL   1
volatile uint8_t current_mode = MODE_PLAYER;

#ifndef TERMINAL_BUTTON_DEBUG
#define TERMINAL_BUTTON_DEBUG 0
#endif

#define TIM_ARR_VAL         3844
#define TIM_CCR_HSYNC       955
#define TOTAL_LINES         372
#define FB_H                350
#define VISIBLE_LINES       350
#define VSYNC_START         350
#define VSYNC_END           363

#define FORMAT_MAGIC        0x42415050
#define FORMAT_MAGIC_HQ     0x42415051

/*
 * Legacy FLASH mode keeps the full frame index table in RAM.
 * SD mode uses a small cached frame index and is not limited by MAX_FRAMES_FLASH.
 */
#define MAX_FRAMES_FLASH    10000
#define HEADER_SIZE         32

/*
 * SD index cache size.
 * 512 entries = 2048 bytes.
 * At 30 FPS this refills roughly every 17 seconds.
 * If RAM is tight, reduce to 256.
 */
#define INDEX_CACHE_ENTRIES 512

char video_title[12];
uint32_t g_total_frames = 0;
uint32_t g_audio_start_addr = 0;
uint32_t g_adpcm_max_samples = 0;

/* Full index table is still used for FLASH compatibility. */
uint32_t frame_addresses[MAX_FRAMES_FLASH];

/* Cached frame index for SD mode. */
static uint32_t index_cache[INDEX_CACHE_ENTRIES] __attribute__((aligned(4)));
static uint32_t index_cache_first = 0xFFFFFFFFu;
static uint32_t index_cache_count = 0;
static uint8_t  g_use_index_cache = 0;

/* Diagnostics for SD index cache. */
volatile uint32_t diag_index_cache_misses = 0;
volatile uint32_t diag_index_cache_load_max_cycles = 0;

uint8_t g_wash_effect = 0;
uint8_t g_stats_enabled = 0;
uint8_t g_quality_flags = 0;
uint32_t g_audio_sample_rate = 8000;
uint32_t g_audio_active_frames = 512;
uint8_t g_use_video_cache = 0;
volatile uint8_t g_frame_read_error = 0;

#define AUDIO_BUF_MAX_FRAMES 2048
#define COLS        40
#define MAX_ROWS    44
#define RX_SIZE     256

uint8_t frame_buf[FB_H][40] __attribute__((section(".ccmram"), aligned(4)));
uint8_t fb2[FB_H][40]       __attribute__((section(".ccmram"), aligned(4)));

static volatile uint8_t (*disp_buf)[40];
static uint8_t (*work_buf)[40];
static volatile uint8_t (*pending_buf)[40];

volatile uint16_t current_line = 0;
volatile uint32_t frame_counter = 0;

volatile uint32_t stat_skipped = 0;
volatile uint32_t stat_flash_errors = 0;
volatile uint32_t stat_last_frame_tick = 0;

volatile uint32_t audio_buf[AUDIO_BUF_MAX_FRAMES];
volatile uint32_t total_samples = 0;
volatile uint8_t audio_free_half = 0;

int32_t adpcm_pred = 0;
int32_t adpcm_idx = 0;
uint32_t adpcm_pos = 0;
uint8_t adpcm_nib = 0;
uint8_t adpcm_byte = 0;
uint32_t adpcm_total = 0;

static uint16_t player_line_map[VISIBLE_LINES];

uint8_t screen[MAX_ROWS][COLS];
uint8_t screen_invert[MAX_ROWS][COLS];
volatile uint8_t need_redraw = 0;
volatile uint8_t cursor_col = 0;
volatile uint8_t cursor_row = 0;
uint8_t cursor_on = 0;
uint8_t cell_h = 14;
uint8_t rows = 25;
uint8_t glyph_off = 3;
uint8_t use14 = 0;

volatile uint8_t rx_buf[RX_SIZE];
volatile uint8_t rx_head = 0;
volatile uint8_t rx_tail = 0;

uint8_t frame_decode_buffer[16384];
uint8_t audio_cache[2048];
uint32_t audio_cache_pos = 0;
uint32_t audio_cache_len = 0;
uint32_t audio_file_pos = 0;

static const int16_t step_table[89] = {
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,
    34,37,41,45,50,55,60,66,73,80,88,97,107,118,
    130,143,157,173,190,209,230,253,279,307,
    337,371,408,449,494,544,598,658,724,796,
    876,963,1060,1166,1282,1411,1552,1707,1878,2066,
    2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,
    5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,
    15289,16818,18500,20350,22385,24623,27086,29794,32767
};

static const int8_t index_table[16] = {
    -1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8
};
volatile uint32_t diag_audio_read_max = 0;
volatile uint32_t diag_audio_fill_max = 0;
volatile uint32_t diag_decode_max = 0;
volatile uint32_t diag_decode_read_max = 0;
volatile uint32_t diag_decode_parse_max = 0;
volatile uint32_t diag_max_frame_bytes = 0;

volatile uint32_t audio_req_cycle[2] = {0, 0};
volatile uint32_t audio_fill_latency_max = 0;
volatile uint32_t audio_req_overrun = 0;
volatile uint32_t audio_service_total_max = 0;
volatile uint32_t audio_dma_error_count = 0;

static void dwt_init(void)
{
    CoreDebug->DEMCR |= (1UL << 24); // TRCENA
    DWT->CYCCNT = 0;
    DWT->CTRL |= 1UL; // CYCCNTENA
}

// ============================================================================
// СИСТЕМНОЕ ТАКТИРОВАНИЕ
// ============================================================================
void SystemClock_Config(void) {
    RCC->CR |= RCC_CR_HSION;
    while(!(RCC->CR & RCC_CR_HSIRDY));
    RCC->CR &= ~RCC_CR_PLLON;
    while(RCC->CR & RCC_CR_PLLRDY);
    RCC->CR |= RCC_CR_HSEON;
    while(!(RCC->CR & RCC_CR_HSERDY));
    RCC->PLLCFGR = (8u << 0)  |
               (336u << 6) |
               (0u << 16)  |
               RCC_PLLCFGR_PLLSRC_HSE |
               (7u << 24);
    RCC->CR |= RCC_CR_PLLON;
    while(!(RCC->CR & RCC_CR_PLLRDY));
    RCC->PLLI2SCFGR = (258 << 6) | (3 << 28);
    RCC->CR |= RCC_CR_PLLI2SON;
    while(!(RCC->CR & RCC_CR_PLLI2SRDY));
    RCC->CFGR &= ~RCC_CFGR_I2SSRC;
    FLASH->ACR = FLASH_ACR_LATENCY_5WS;
    RCC->CFGR |= RCC_CFGR_HPRE_DIV1|RCC_CFGR_PPRE1_DIV4|RCC_CFGR_PPRE2_DIV2|RCC_CFGR_SW_PLL;
    while((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL);
    SystemCoreClockUpdate();
}

// ============================================================================
// ВИДЕО-ГЕНЕРАТОР
// ============================================================================
void enable_video(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM4EN;
    GPIOB->MODER = (GPIOB->MODER & ~((3U<<(PIN_HSYNC*2))|(3U<<(PIN_VSYNC*2)))) | 
                   ((2U<<(PIN_HSYNC*2))|(1U<<(PIN_VSYNC*2)));
    GPIOB->AFR[0] = (GPIOB->AFR[0] & ~(0xFU<<(PIN_HSYNC*4))) | (2U<<(PIN_HSYNC*4));
    GPIOB->BSRR = (1U << PIN_VSYNC);
    GPIOB->MODER = (GPIOB->MODER & ~(3U<<(PIN_VIDEO*2))) | (1U<<(PIN_VIDEO*2));
    GPIOB->BSRR = (1U << (PIN_VIDEO+16));
    TIM4->PSC = 0;
    TIM4->ARR = TIM_ARR_VAL;
    TIM4->CCR1 = TIM_CCR_HSYNC;
    TIM4->CCMR1 = (6U<<4)|(1U<<3);
    TIM4->CCER = 1;
    TIM4->DIER = 2;
    TIM4->CR1 = 1;
    NVIC_SetPriority(TIM4_IRQn, 0);
    NVIC->ISER[0] |= (1U << 30);
    __asm__ volatile ("cpsie i");
}

// ============================================================================
// ТЕРМИНАЛ: функции отрисовки
// ============================================================================
uint8_t UART1_Tx(uint8_t d);

void blit_cell(uint8_t col, uint8_t row, uint8_t invert) {
    if (col >= COLS || row >= rows) return;
    if ((row * cell_h + cell_h) > FB_H) return;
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
        frame_buf[row * cell_h + r][col] = g;
    }
}

void redraw_all(void) { need_redraw = 1; }
void clear_screen(void) {
    while (current_line < VSYNC_START) { IWDG->KR = 0xAAAA; }
    memset(frame_buf, 0, sizeof(frame_buf));
    memset(screen_invert, 0, sizeof(screen_invert));
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < COLS; c++) screen[r][c] = ' ';
    cursor_col = 0; cursor_row = 0;
}

void scroll_up(void) {
    while (current_line < VSYNC_START) { IWDG->KR = 0xAAAA; }
    if (cursor_on) { blit_cell(cursor_col, cursor_row, 0); }
    memmove(&frame_buf[0][0], &frame_buf[cell_h][0], (FB_H-cell_h)*40);
    memset(&frame_buf[FB_H-cell_h][0], 0, cell_h*40);
    memmove(&screen[0][0], &screen[1][0], (rows-1)*COLS);
    memmove(&screen_invert[0][0], &screen_invert[1][0], (rows-1)*COLS);
    for (int c = 0; c < COLS; c++) screen[rows-1][c] = ' ';
    memset(&screen_invert[rows-1][0], 0, COLS);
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
        else if (cursor_row > 0) { cursor_row--; cursor_col = COLS-1; }
        screen[cursor_row][cursor_col] = ' ';
        blit_cell(cursor_col, cursor_row, 0);
    } else if (ch == '\f') clear_screen();
    else if (ch == '\t') {
        do { screen[cursor_row][cursor_col]=' '; blit_cell(cursor_col,cursor_row,0);
             cursor_col++; if (cursor_col>=COLS) newline(); } while (cursor_col % 8);
    } else if ((ch >= 32 && ch < 127) || ch >= 0x80) {
        screen[cursor_row][cursor_col] = ch;
        screen_invert[cursor_row][cursor_col] = 0;
        blit_cell(cursor_col, cursor_row, 0);
        cursor_col++; if (cursor_col >= COLS) newline();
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
            cursor_col++; if (cursor_col >= COLS) newline();
        }
    }
}

void cursor_to(int r, int c) {
    if (r < 0) r = 0;
    if (r >= rows) r = rows - 1;
    if (c < 0) c = 0;
    if (c >= COLS) c = COLS - 1;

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
        for (int c = 0; c < COLS; c++) {
            screen[r][c] = (r%2==0)?'I':((c%2)?'-':'I');
            blit_cell(c, r, 0);
        }
    cursor_col=0; cursor_row=0; redraw_all();
}

// ============================================================================
// ТЕРМИНАЛ: парсер ANSI
// ============================================================================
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
        if (ch == 0x15) { for(int c=cursor_col;c<COLS;c++){screen[cursor_row][c]=' ';blit_cell(c,cursor_row,0);} return; }
        if (ch == 0x14) { test_pattern(); return; }
        if (USART1->SR & USART_SR_TXE) { USART1->DR = ch; }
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
                    for (int r = 0; r < cr; r++) for (int c = 0; c < COLS; c++) { screen[r][c]=' '; screen_invert[r][c]=0; blit_cell(c,r,0); }
                    for (int c = 0; c <= cc; c++) { screen[cr][c]=' '; screen_invert[cr][c]=0; blit_cell(c,cr,0); }
                } else {
                    for (int c = cc; c < COLS; c++) { screen[cr][c]=' '; screen_invert[cr][c]=0; blit_cell(c,cr,0); }
                    for (int r = cr+1; r < rows; r++) for (int c = 0; c < COLS; c++) { screen[r][c]=' '; screen_invert[r][c]=0; blit_cell(c,r,0); }
                } break;
            }
            case 'K': {
                int cr = cursor_row, cc = cursor_col;
                int kmode = (have_prm && params[0] <= 2) ? params[0] : 0;
                if (kmode == 2) { for (int c = 0; c < COLS; c++) { screen[cr][c]=' '; screen_invert[cr][c]=0; blit_cell(c,cr,0); } }
                else if (kmode == 1) { for (int c = 0; c <= cc; c++) { screen[cr][c]=' '; screen_invert[cr][c]=0; blit_cell(c,cr,0); } }
                else { for (int c = cc; c < COLS; c++) { screen[cr][c]=' '; screen_invert[cr][c]=0; blit_cell(c,cr,0); } }
                break;
            }
        }
        st=ST_NORM; nparams=0; have_prm=0; params[0]=params[1]=params[2]=params[3]=0;
    }
}

// ============================================================================
// UART1
// ============================================================================
void USART1_Init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN; RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
    GPIOA->MODER = (GPIOA->MODER & ~((3U<<(9*2))|(3U<<(10*2)))) | ((2U<<(9*2))|(2U<<(10*2)));
    GPIOA->OSPEEDR |= ((3U<<(9*2))|(3U<<(10*2)));
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~((0xFU<<4)|(0xFU<<8))) | ((7U<<4)|(7U<<8));
    GPIOA->PUPDR = (GPIOA->PUPDR & ~(3U<<(10*2))) | (1U<<(10*2));
    USART1->BRR = 0x2D9;
    USART1->CR1 = USART_CR1_UE|USART_CR1_TE|USART_CR1_RE|USART_CR1_RXNEIE;
    NVIC_SetPriority(USART1_IRQn, 2);
    NVIC->ISER[1] |= (1U << (37-32));
}
uint8_t UART1_Tx(uint8_t d) { while(!(USART1->SR & USART_SR_TXE)); USART1->DR=d; return d; }

// ============================================================================
// АУДИО: IMA ADPCM декодер + I2S через DMA
// ============================================================================
int16_t adpcm_decode(uint8_t nib) {
    int32_t step = step_table[adpcm_idx];
    int32_t diff = step >> 3;
    if (nib & 4) diff += step;
    if (nib & 2) diff += step >> 1;
    if (nib & 1) diff += step >> 2;
    if (nib & 8) diff = -diff;
    adpcm_pred += diff;
    if (adpcm_pred > 32767) adpcm_pred = 32767;
    if (adpcm_pred < -32768) adpcm_pred = -32768;
    adpcm_idx += index_table[nib];
    if (adpcm_idx < 0) adpcm_idx = 0;
    if (adpcm_idx > 88) adpcm_idx = 88;
    return (int16_t)adpcm_pred;
}

static uint8_t get_audio_byte(void)
{
    if (audio_cache_pos >= audio_cache_len)
    {
        uint32_t t0 = DWT->CYCCNT;

        int rd = media_audio_read(audio_cache, sizeof(audio_cache));

        uint32_t dt = DWT->CYCCNT - t0;
        if (dt > diag_audio_read_max)
        {
            diag_audio_read_max = dt;
        }

        if (rd <= 0)
        {
            audio_cache_len = 0;
            audio_cache_pos = 0;
            return 0;
        }

        audio_cache_len = (uint32_t)rd;
        audio_cache_pos = 0;
    }

    return audio_cache[audio_cache_pos++];
}

void fill_audio_half(uint8_t half)
{
    uint32_t t0 = DWT->CYCCNT;
    uint32_t req_time = audio_req_cycle[half];

    if (req_time != 0)
    {
        uint32_t lat = t0 - req_time;
        if (lat > audio_fill_latency_max)
        {
            audio_fill_latency_max = lat;
        }

        audio_req_cycle[half] = 0;
    }

    uint32_t half_frames = g_audio_active_frames / 2u;
    volatile uint32_t *buf = (volatile uint32_t *)&audio_buf[half * half_frames];
    int frames_to_fill = (int)half_frames;

    if (g_quality_flags & 0x01)
    {
        if (g_quality_flags & 0x04)
        {
            /* 16-bit signed PCM, little-endian */
            for (int i = 0; i < frames_to_fill; i++)
            {
                if (adpcm_total < g_adpcm_max_samples)
                {
                    uint8_t lo = get_audio_byte();
                    uint8_t hi = get_audio_byte();
                    int16_t s = (int16_t)((uint16_t)lo | ((uint16_t)hi << 8));
                    int16_t s_safe = (int16_t)((int32_t)s * 3 / 8);
                    buf[i] = ((uint32_t)(uint16_t)s_safe << 16) | (uint16_t)s_safe;
                    adpcm_total++;
                }
                else
                {
                    buf[i] = 0;
                }
            }
        }
        else
        {
            /* 8-bit unsigned PCM, 128 = silence */
            for (int i = 0; i < frames_to_fill; i++)
            {
                if (adpcm_total < g_adpcm_max_samples)
                {
                    uint8_t raw_sample = get_audio_byte();
                    int16_t s = ((int16_t)raw_sample - 128) << 8;
                    s = s >> 1;
                    buf[i] = ((uint32_t)(uint16_t)s << 16) | (uint16_t)s;
                    adpcm_total++;
                }
                else
                {
                    buf[i] = 0;
                }
            }
        }
    }
    else
    {
        /* IMA ADPCM (legacy / flash) */
        for (int i = 0; i < frames_to_fill; i++)
        {
            int16_t s = 0;
            if (adpcm_total < g_adpcm_max_samples)
            {
                if (adpcm_nib == 0)
                {
                    adpcm_byte = get_audio_byte();
                    s = adpcm_decode(adpcm_byte & 0x0F);
                    adpcm_nib = 1;
                }
                else
                {
                    s = adpcm_decode((adpcm_byte >> 4) & 0x0F);
                    adpcm_nib = 0;
                }
                adpcm_total++;
            }
            int16_t s_safe = (int16_t)((int32_t)s * 3 / 8);
            buf[i] = ((uint32_t)(uint16_t)s_safe << 16) | (uint16_t)s_safe;
        }
    }

    uint32_t t_end = DWT->CYCCNT;

    uint32_t dt = t_end - t0;
    if (dt > diag_audio_fill_max)
    {
        diag_audio_fill_max = dt;
    }

    if (req_time != 0)
    {
        uint32_t total_service = t_end - req_time;
        if (total_service > audio_service_total_max)
        {
            audio_service_total_max = total_service;
        }
    }
}

static void fill_audio_silence(uint8_t half)
{
    if (audio_req_cycle[half] != 0)
    {
        audio_req_cycle[half] = 0;
    }

    uint32_t half_frames = g_audio_active_frames / 2u;
    volatile uint32_t *buf = (volatile uint32_t *)&audio_buf[half * half_frames];
    int frames_to_fill = (int)half_frames;

    for (int i = 0; i < frames_to_fill; i++)
    {
        buf[i] = 0;
    }
}

void Audio_Init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_SPI2EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA1EN | RCC_AHB1ENR_GPIOBEN;

    // PB12 = I2S2_WS (LRCK)
    GPIOB->MODER = (GPIOB->MODER & ~(3U<<(12*2))) | (2U<<(12*2));
    GPIOB->OSPEEDR |= (3U<<(12*2));
    GPIOB->PUPDR &= ~(3U<<(12*2));
    GPIOB->AFR[1] = (GPIOB->AFR[1] & ~(0xFU<<((12-8)*4))) | (5U<<((12-8)*4));

    // PB13 = I2S2_CK (BCK)
    GPIOB->MODER = (GPIOB->MODER & ~(3U<<(13*2))) | (2U<<(13*2));
    GPIOB->OSPEEDR |= (3U<<(13*2));
    GPIOB->PUPDR &= ~(3U<<(13*2));
    GPIOB->AFR[1] = (GPIOB->AFR[1] & ~(0xFU<<((13-8)*4))) | (5U<<((13-8)*4));

    // PB15 = I2S2_SD (DIN)
    GPIOB->MODER = (GPIOB->MODER & ~(3U<<(15*2))) | (2U<<(15*2));
    GPIOB->OSPEEDR |= (3U<<(15*2));
    GPIOB->PUPDR &= ~(3U<<(15*2));
    GPIOB->AFR[1] = (GPIOB->AFR[1] & ~(0xFU<<((15-8)*4))) | (5U<<((15-8)*4));

    // Полностью глушим I2S перед перенастройкой.
    SPI2->CR1 &= ~SPI_CR1_SPE;
    SPI2->I2SCFGR = 0;
    SPI2->I2SPR = 0;

    uint32_t i2spr = (g_audio_sample_rate >= 48000u) ? 28u : 168u;
    SPI2->I2SPR = (0 << 8) | i2spr;
    SPI2->I2SCFGR = (1U<<11) | (2U<<8);

    DMA1_Stream4->CR &= ~DMA_SxCR_EN;
    while (DMA1_Stream4->CR & DMA_SxCR_EN)
    {
        IWDG->KR = 0xAAAA;
    }

    DMA1->HIFCR = DMA_HIFCR_CTCIF4 |
                  DMA_HIFCR_CHTIF4 |
                  DMA_HIFCR_CTEIF4 |
                  DMA_HIFCR_CDMEIF4 |
                  DMA_HIFCR_CFEIF4;

    DMA1_Stream4->PAR = (uint32_t)&SPI2->DR;
    DMA1_Stream4->M0AR = (uint32_t)audio_buf;
    DMA1_Stream4->NDTR = g_audio_active_frames * 2u;

    DMA1_Stream4->CR = (0U<<25) |
                       (2U<<16) |
                       (2U<<13) |
                       (1U<<11) |
                       (1U<<10) |
                       (1U<<8)  |
                       (1U<<6)  |
                       (1U<<2);

    DMA1_Stream4->FCR = DMA_SxFCR_DMDIS | (3U << 0);
    DMA1_Stream4->CR |= (1U<<4) | (1U<<3);

    NVIC_SetPriority(DMA1_Stream4_IRQn, 1);
    NVIC->ISER[0] |= (1U << 15);

    SPI2->CR2 |= SPI_CR2_TXDMAEN;

    DMA1_Stream4->CR |= DMA_SxCR_EN;

    SPI2->I2SCFGR |= (1U << 10); // I2SEN
    SPI2->CR1 |= SPI_CR1_SPE;    // SPI/I2S enable
}

void Audio_Stop(void)
{
    SPI2->CR1 &= ~SPI_CR1_SPE;
    SPI2->I2SCFGR &= ~(1U << 10);

    DMA1_Stream4->CR &= ~DMA_SxCR_EN;

    while (DMA1_Stream4->CR & DMA_SxCR_EN)
    {
        IWDG->KR = 0xAAAA;
    }

    DMA1->HIFCR = DMA_HIFCR_CTCIF4 |
                  DMA_HIFCR_CHTIF4 |
                  DMA_HIFCR_CTEIF4 |
                  DMA_HIFCR_CDMEIF4 |
                  DMA_HIFCR_CFEIF4;
}

// ============================================================================
// ПЛЕЕР: отрисовка текста
// ============================================================================
int get_font_idx(char c) {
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

void draw_text_advanced(uint8_t t[FB_H][40], const char* s, int x, int y, int double_size) {
    int pos = x;
    while (*s) {
        char c = *s;
        int idx = get_font_idx(c);
        if (idx >= 0) {
            for (int r = 0; r < 16; r++) {
                uint8_t ln = font16[idx][r];
                for (int col = 0; col < 8; col++) {
                    if (ln & (1 << (7 - col))) {
                        if (double_size) {
                            int base_x = pos + col * 2;
                            int base_y = y + r * 2;
                            for (int dy = 0; dy < 2; dy++) {
                                for (int dx = 0; dx < 2; dx++) {
                                    int px = base_x + dx;
                                    int py = base_y + dy;
                                    if (px < 320 && py < 240) {
                                        t[py][px / 8] |= (1 << (7 - (px % 8)));
                                    }
                                }
                            }
                        } else {
                            int px = pos + col;
                            int py = y + r;
                            if (px < 320 && py < 240) {
                                t[py][px / 8] |= (1 << (7 - (px % 8)));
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

// ============================================================================
// POST scroll helpers
// ============================================================================

// Если у вас реально видно 13 строк, можно поставить 12.
// Но чтобы гарантированно не резало нижнюю строку, лучше начать с 11.
// Если станет слишком рано скроллить — поменяйте на 12.
#ifndef POST_SCROLL_AFTER
#define POST_SCROLL_AFTER 13
#endif

int msg_y = 0;

static void post_clear_line(int line)
{
    int y = 10 + line * 16;

    for (int r = 0; r < 16; r++)
    {
        int py = y + r;
        if (py >= 0 && py < FB_H)
        {
            memset(frame_buf[py], 0, 40);
        }
    }
}

static void post_scroll_if_needed(void)
{
    while (msg_y >= POST_SCROLL_AFTER)
    {
        memmove(&frame_buf[0][0], &frame_buf[16][0], (FB_H - 16) * 40);
        memset(&frame_buf[FB_H - 16][0], 0, 16 * 40);
        msg_y--;
    }
}

void print_post_line(const char* t, uint32_t delay_ticks)
{
    post_scroll_if_needed();
    post_clear_line(msg_y);
    draw_text_advanced(frame_buf, t, 10, 10 + msg_y * 16, 0);
    msg_y++;

    for (volatile int j = 0; j < delay_ticks; j++)
    {
        IWDG->KR = 0xAAAA;
    }
}

void post_update_last(const char* t)
{
    if (msg_y > 0)
    {
        msg_y--;
        post_clear_line(msg_y);
        draw_text_advanced(frame_buf, t, 10, 10 + msg_y * 16, 0);
        msg_y++;
    }
}

// Совместимость со старым кодом
void bios_print_ext(const char* t, uint32_t delay_ticks)
{
    print_post_line(t, delay_ticks);
}

// ============================================================================
// ПЛЕЕР: декодирование кадра из SD-карты
// ============================================================================

static uint8_t video_cache[8192] __attribute__((aligned(4)));
static uint32_t video_cache_start = 0;
static uint32_t video_cache_end = 0;

static void video_cache_reset(void)
{
    video_cache_start = 0;
    video_cache_end = 0;
}

static int video_cache_copy(uint32_t offset, uint8_t *dst, uint32_t len)
{
    if (len == 0) return 1;
    if (len > sizeof(video_cache)) return 0;

    if (offset >= video_cache_start && offset + len <= video_cache_end)
    {
        memcpy(dst, video_cache + (offset - video_cache_start), len);
        return 1;
    }

    int rd = media_read_at(offset, video_cache, sizeof(video_cache));
    if (rd <= 0) return 0;

    video_cache_start = offset;
    video_cache_end = offset + (uint32_t)rd;

    if (offset + len > video_cache_end) return 0;

    memcpy(dst, video_cache, len);
    return 1;
}

static void index_cache_reset(void)
{
    index_cache_first = 0xFFFFFFFFu;
    index_cache_count = 0;
}

static int index_cache_load_block(uint32_t first)
{
    if (first >= g_total_frames)
    {
        return 0;
    }

    uint32_t remaining = g_total_frames - first;
    uint32_t n = (remaining < INDEX_CACHE_ENTRIES) ? remaining : INDEX_CACHE_ENTRIES;

    uint32_t offset = HEADER_SIZE + first * 4u;
    uint32_t len = n * 4u;

    uint32_t t0 = DWT->CYCCNT;

    int rd = media_read_at(offset, index_cache, len);

    uint32_t dt = DWT->CYCCNT - t0;
    if (dt > diag_index_cache_load_max_cycles)
    {
        diag_index_cache_load_max_cycles = dt;
    }

    if (rd != (int)len)
    {
        index_cache_first = 0xFFFFFFFFu;
        index_cache_count = 0;
        return 0;
    }

    index_cache_first = first;
    index_cache_count = n;

    diag_index_cache_misses++;

    return 1;
}

static int get_frame_address(uint32_t idx, uint32_t *addr)
{
    if (addr == 0)
    {
        return 0;
    }

    /*
     * FLASH legacy path:
     * full table was loaded at file open.
     */
    if (!g_use_index_cache)
    {
        if (idx >= MAX_FRAMES_FLASH)
        {
            return 0;
        }

        *addr = frame_addresses[idx];
        return 1;
    }

    /*
     * SD cached path.
     */
    if (idx >= g_total_frames)
    {
        return 0;
    }

    if (index_cache_first != 0xFFFFFFFFu &&
        idx >= index_cache_first &&
        idx < index_cache_first + index_cache_count)
    {
        *addr = index_cache[idx - index_cache_first];
        return 1;
    }

    uint32_t block = (idx / INDEX_CACHE_ENTRIES) * INDEX_CACHE_ENTRIES;

    if (!index_cache_load_block(block))
    {
        return 0;
    }

    *addr = index_cache[idx - block];
    return 1;
}


void decode_frame(uint32_t idx)
{
    uint32_t t0 = DWT->CYCCNT;

    uint32_t cur_addr = 0;
    uint32_t next_addr = 0;

    if (!get_frame_address(idx, &cur_addr))
    {
        g_frame_read_error = 1;
        return;
    }

    if (idx + 1 < g_total_frames)
    {
        if (!get_frame_address(idx + 1, &next_addr))
        {
            g_frame_read_error = 1;
            return;
        }
    }
    else
    {
        next_addr = g_audio_start_addr;
    }

    if (next_addr <= cur_addr)
    {
        g_frame_read_error = 1;
        return;
    }

    uint32_t raw_bytes_to_read = next_addr - cur_addr;

    if (raw_bytes_to_read > diag_max_frame_bytes)
    {
        diag_max_frame_bytes = raw_bytes_to_read;
    }

    uint32_t bytes_to_read = raw_bytes_to_read;

    if (bytes_to_read > sizeof(frame_decode_buffer))
    {
        bytes_to_read = sizeof(frame_decode_buffer);
    }

    uint8_t read_failed = 0;

    if (g_use_video_cache)
    {
        if (!video_cache_copy(cur_addr, frame_decode_buffer, bytes_to_read))
        {
            int rd = media_read_at(cur_addr, frame_decode_buffer, bytes_to_read);

            if (rd <= 0 || rd != (int)bytes_to_read)
            {
                read_failed = 1;
            }
        }
    }
    else
    {
        int rd = media_read_at(cur_addr, frame_decode_buffer, bytes_to_read);

        if (rd <= 0 || rd != (int)bytes_to_read)
        {
            read_failed = 1;
        }
    }

    uint32_t t_after_read = DWT->CYCCNT;
    uint32_t read_dt = t_after_read - t0;

    if (read_dt > diag_decode_read_max)
    {
        diag_decode_read_max = read_dt;
    }

    if (read_failed)
    {
        g_frame_read_error = 1;

        uint32_t total_dt = DWT->CYCCNT - t0;

        if (total_dt > diag_decode_max)
        {
            diag_decode_max = total_dt;
        }

        return;
    }

    uint8_t *ptr = frame_decode_buffer;

    while (ptr < frame_decode_buffer + bytes_to_read)
    {
        uint16_t ti = *(uint16_t*)ptr;
        ptr += 2;

        if (ti == 0xFFFF)
        {
            break;
        }

        uint8_t m = *ptr++;

        uint32_t tx = ti % 40;
        uint32_t ty = ti / 40;
        uint32_t base = ty * 8;

        if (base + 7 < FB_H)
        {
            for (int r = 0; r < 8; r++)
            {
                if (m & (1 << r))
                {
                    work_buf[base + r][tx] = *ptr++;
                }
            }
        }
        else
        {
            for (int r = 0; r < 8; r++)
            {
                if (m & (1 << r))
                {
                    ptr++;
                }
            }
        }
    }

    uint32_t t_end = DWT->CYCCNT;

    uint32_t parse_dt = t_end - t_after_read;

    if (parse_dt > diag_decode_parse_max)
    {
        diag_decode_parse_max = parse_dt;
    }

    uint32_t total_dt = t_end - t0;

    if (total_dt > diag_decode_max)
    {
        diag_decode_max = total_dt;
    }
}

// ============================================================================
// ОБРАБОТЧИКИ ПРЕРЫВАНИЙ
// ============================================================================
void TIM4_IRQHandler(void) {
    TIM4->SR &= ~2U;
    if (current_line >= VSYNC_START && current_line < VSYNC_END)
        GPIOB->BSRR = (1U << (PIN_VSYNC+16));
    else
        GPIOB->BSRR = (1U << PIN_VSYNC);
    if (current_line < VISIBLE_LINES) {
        uint32_t vo = (1U<<(PIN_VIDEO+16)), vn = (1U<<PIN_VIDEO);
        uint16_t sy;
        if (current_mode == MODE_TERMINAL) {
            sy = current_line;
            if (sy >= FB_H) sy = FB_H - 1;
        } else {
            sy = player_line_map[current_line];
        }
        volatile uint8_t *row = disp_buf[sy];
        for (int b = 0; b < 40; b++) {
            uint8_t p = row[b];
            GPIOB->BSRR = (p & 0x80) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x40) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x20) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x10) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x08) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x04) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x02) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x01) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop");
        }
        GPIOB->BSRR = vo;
    } else {
        GPIOB->BSRR = (1U << (PIN_VIDEO+16));
    }
    current_line++;
    if (current_line >= TOTAL_LINES) {
        current_line = 0;
        frame_counter++;
        if (pending_buf) {
            work_buf = (uint8_t (*)[40])disp_buf;
            disp_buf = pending_buf;
            pending_buf = 0;
        }
    }
}

volatile uint32_t dma_irq_count = 0;

void DMA1_Stream4_IRQHandler(void) {
    dma_irq_count++;

    uint32_t half_frames = g_audio_active_frames / 2u;

    if (DMA1->HISR & DMA_HISR_HTIF4) {
        DMA1->HIFCR = DMA_HIFCR_CHTIF4;

        if (audio_req_cycle[0] != 0) {
            audio_req_overrun++;
        }

        audio_req_cycle[0] = DWT->CYCCNT;
        audio_free_half = 0;
        total_samples += half_frames;
    }

    if (DMA1->HISR & DMA_HISR_TCIF4) {
        DMA1->HIFCR = DMA_HIFCR_CTCIF4;

        if (audio_req_cycle[1] != 0) {
            audio_req_overrun++;
        }

        audio_req_cycle[1] = DWT->CYCCNT;
        audio_free_half = 1;
        total_samples += half_frames;
    }

    if (DMA1->HISR & (DMA_HISR_TEIF4 | DMA_HISR_FEIF4)) {
        DMA1->HIFCR = DMA_HIFCR_CTEIF4 | DMA_HIFCR_CFEIF4;
        audio_dma_error_count++;
    }
}

void USART1_IRQHandler(void) {
    if (USART1->SR & USART_SR_RXNE) {
        uint8_t b = (uint8_t)(USART1->DR & 0xFF);
        uint8_t next = (rx_head + 1) & (RX_SIZE - 1);
        if (next != rx_tail) {
            rx_buf[rx_head] = b;
            rx_head = next;
        }
    }
}

// ============================================================================
// ТЕРМИНАЛ: главный цикл
// ============================================================================

void terminal_main(void)
{
    current_mode = MODE_TERMINAL;

    USART1_Init();

#if TERMINAL_BUTTON_DEBUG
    button_init();

    // PB1 as button indicator.
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    GPIOB->MODER &= ~(3U << (1 * 2));
    GPIOB->MODER |= (1U << (1 * 2));
#endif

    clear_screen();

    print_str("========================================\r\n");
    print_str("  ");
    print_str_inverted("N1CK@Z0T");
    print_str(" EGA TERMINAL v3.1\r\n");
    print_str("  COPYLEFT ");
    print_str_inverted("N1CK@Z0T");
    print_str(" CORES, 2026\r\n");
    print_str("  411 R1GH7S PWN3D.\r\n");
    print_str("========================================\r\n\r\n");

    print_str("Ctrl+D: dense / Ctrl+B: large\r\n");
    print_str("Ctrl+T: test / Ctrl+L: clear\r\n");
#if TERMINAL_BUTTON_DEBUG
    print_str("Button: PB0\r\n");
    print_str("Stable: 0=pressed, 1=released\r\n");
    print_str("Events: S=single, D=double, L=long\r\n");
#endif
    print_str("\r\nReady...\r\n> ");

    redraw_all();

    uint8_t last_blink = 0;
#if TERMINAL_BUTTON_DEBUG
    int last_stable_printed = (int)button_is_pressed();
#endif

    while (1)
    {
        IWDG->KR = 0xAAAA;

#if TERMINAL_BUTTON_DEBUG
        button_event_t ev;

        do
        {
            ev = button_poll();

            if (ev == BTN_EVENT_SINGLE)
            {
                UART1_Tx('S');
                put_char('S');
            }
            else if (ev == BTN_EVENT_DOUBLE)
            {
                UART1_Tx('D');
                put_char('D');
            }
            else if (ev == BTN_EVENT_LONG)
            {
                UART1_Tx('L');
                put_char('L');
            }
        }
        while (ev != BTN_EVENT_NONE);

        uint8_t pressed = button_is_pressed();

        if (pressed)
        {
            GPIOB->BSRR = (1U << 1);
        }
        else
        {
            GPIOB->BSRR = (1U << 17);
        }

        if ((int)pressed != last_stable_printed)
        {
            last_stable_printed = (int)pressed;

            char c = pressed ? '0' : '1';
            UART1_Tx((uint8_t)c);
            put_char((uint8_t)c);
        }
#endif

        while (rx_tail != rx_head)
        {
            term_in((char)rx_buf[rx_tail]);
            rx_tail = (rx_tail + 1) & (RX_SIZE - 1);
        }

        if (need_redraw)
        {
            need_redraw = 0;

            for (int r = 0; r < rows; r++)
            {
                for (int c = 0; c < COLS; c++)
                {
                    blit_cell(c, r, 0);
                }
            }
        }

        uint8_t b = (frame_counter / 30) & 1;

        if (b != last_blink)
        {
            last_blink = b;
            cursor_on = b;
            blit_cell(cursor_col, cursor_row, b);
        }
    }
}

// ============================================================================
// ПЛЕЕР: главный цикл
// ============================================================================

// ============================================================================
// Структура заголовка (как в рабочей тестовой версии)
// ============================================================================
typedef struct {
    uint32_t magic;           // 4 байта: 0x42415050 ("BAPP") или 0x42415051 ("BAHQ")
    char title[12];           // 12 байт
    uint32_t total_frames;    // 4 байта
    uint32_t audio_start;     // 4 байта
    uint32_t sample_count;    // 4 байта
    uint8_t wash;             // 1 байт
    uint8_t stats;            // 1 байт
    uint8_t q_flags;          // 1 байт: bit0=PCM_AUDIO, bit1=HIGH_DETAIL_VIDEO
    uint8_t padding;          // 1 байт, чтобы структура осталась ровно 32 байта
} VideoHeader;

typedef char video_header_size_check[(sizeof(VideoHeader) == 32) ? 1 : -1];

// ============================================================================
// MENU
// ============================================================================

static media_file_t menu_files[MEDIA_MAX_FILES];
static int menu_file_count = 0;
static int menu_selected = 0;
static int menu_window = 0;

#define MENU_INDEX_RESCAN (-1)
#define MENU_MAX_VISIBLE 12
#define MENU_LEFT        10
#define MENU_HEADER_Y    10
#define MENU_HELP_Y      26
#define MENU_LIST_Y      42
#define MENU_LINE_H      16

static int menu_capacity(void)
{
    // В FLASH-меню одна строка отдается под RECHECK SD CARD.
    if (media_get_source() == MEDIA_FLASH)
    {
        return MENU_MAX_VISIBLE - 1;
    }

    return MENU_MAX_VISIBLE;
}

static void menu_wait_vsync(void)
{
    while (current_line < VSYNC_START)
    {
        IWDG->KR = 0xAAAA;
    }
}

static void menu_reset_buffers(void)
{
    disp_buf = frame_buf;
    work_buf = fb2;
    pending_buf = 0;
}

static void video_clear_all(void)
{
    menu_wait_vsync();
    menu_reset_buffers();

    memset(frame_buf, 0, sizeof(frame_buf));
    memset(fb2, 0, sizeof(fb2));
}

static void menu_draw(void)
{
    video_clear_all();
    current_mode = MODE_PLAYER;

    char header[40];

    if (media_get_source() == MEDIA_SD)
    {
        snprintf(header, sizeof(header), "SELECT VIDEO SD");
    }
    else if (media_get_source() == MEDIA_FLASH)
    {
        snprintf(header, sizeof(header), "SELECT VIDEO FLASH");
    }
    else
    {
        snprintf(header, sizeof(header), "SELECT VIDEO");
    }

    draw_text_advanced(frame_buf, header, MENU_LEFT, MENU_HEADER_Y, 0);
    draw_text_advanced(frame_buf, "S NEXT  D/L PLAY  HOLD STOP", MENU_LEFT, MENU_HELP_Y, 0);

    int cap = menu_capacity();
    int visible_items = 0;

    for (int i = 0; i < cap; i++)
    {
        int file_index = menu_window + i;

        if (file_index >= menu_file_count)
        {
            break;
        }

        char line[48];
        char size_str[12];

        uint32_t sz = menu_files[file_index].size;

        if (sz == 0)
        {
            snprintf(size_str, sizeof(size_str), "FLASH");
        }
        else if (sz >= 1024 * 1024)
        {
            uint64_t mb10_64 = ((uint64_t)sz * 10ULL) / (1024ULL * 1024ULL);
            uint32_t mb10 = (uint32_t)mb10_64;

            snprintf(size_str,
                     sizeof(size_str),
                     "%lu.%luMB",
                     (unsigned long)(mb10 / 10),
                     (unsigned long)(mb10 % 10));
        }
        else if (sz >= 1024)
        {
            snprintf(size_str,
                     sizeof(size_str),
                     "%luKB",
                     (unsigned long)(sz / 1024));
        }
        else
        {
            snprintf(size_str,
                     sizeof(size_str),
                     "%luB",
                     (unsigned long)sz);
        }

        snprintf(line,
                 sizeof(line),
                 "%c%2d %.15s %s",
                 (file_index == menu_selected) ? '>' : ' ',
                 file_index + 1,
                 menu_files[file_index].name,
                 size_str);

        int y = MENU_LIST_Y + i * MENU_LINE_H;

        if (y + MENU_LINE_H <= 240)
        {
            draw_text_advanced(frame_buf, line, MENU_LEFT, y, 0);
        }

        visible_items++;
    }

    if (media_get_source() == MEDIA_FLASH)
    {
        int rescan_row = visible_items;

        if (rescan_row < MENU_MAX_VISIBLE)
        {
            char line[40];

            int is_rescan_selected = (menu_selected == MENU_INDEX_RESCAN);

            snprintf(line,
                     sizeof(line),
                     "%c RECHECK SD CARD",
                     is_rescan_selected ? '>' : ' ');

            int y = MENU_LIST_Y + rescan_row * MENU_LINE_H;

            if (y + MENU_LINE_H <= 240)
            {
                draw_text_advanced(frame_buf, line, MENU_LEFT, y, 0);
            }
        }
    }
}

static void menu_show_message(const char* msg)
{
    video_clear_all();
    current_mode = MODE_PLAYER;

    char header[40];

    if (media_get_source() == MEDIA_SD)
    {
        snprintf(header, sizeof(header), "SELECT VIDEO SD");
    }
    else if (media_get_source() == MEDIA_FLASH)
    {
        snprintf(header, sizeof(header), "SELECT VIDEO FLASH");
    }
    else
    {
        snprintf(header, sizeof(header), "SELECT VIDEO");
    }

    draw_text_advanced(frame_buf, header, MENU_LEFT, MENU_HEADER_Y, 0);
    draw_text_advanced(frame_buf, "S NEXT  D/L PLAY  HOLD STOP", MENU_LEFT, MENU_HELP_Y, 0);

    // Сообщение рисуем там же, где обычно начинается список файлов.
    draw_text_advanced(frame_buf, msg, MENU_LEFT + 16, MENU_LIST_Y, 0);
}

static void menu_move_selection(int direction)
{
    int cap = menu_capacity();

    if (media_get_source() == MEDIA_FLASH)
    {
        int total_items = menu_file_count + 1; // файлы + RECHECK

        int current_numeric = menu_selected;

        if (current_numeric == MENU_INDEX_RESCAN)
        {
            current_numeric = menu_file_count;
        }

        current_numeric += direction;

        if (current_numeric >= total_items)
        {
            current_numeric = 0;
        }

        if (current_numeric < 0)
        {
            current_numeric = total_items - 1;
        }

        if (current_numeric == menu_file_count)
        {
            menu_selected = MENU_INDEX_RESCAN;

            // Чтобы RECHECK был виден, показываем последние cap файлов.
            menu_window = menu_file_count - cap;

            if (menu_window < 0)
            {
                menu_window = 0;
            }
        }
        else
        {
            menu_selected = current_numeric;

            if (menu_selected < menu_window)
            {
                menu_window = menu_selected;
            }

            if (menu_selected >= menu_window + cap)
            {
                menu_window = menu_selected - cap + 1;
            }

            if (menu_window < 0)
            {
                menu_window = 0;
            }

            if (menu_window + cap > menu_file_count)
            {
                menu_window = menu_file_count - cap;

                if (menu_window < 0)
                {
                    menu_window = 0;
                }
            }
        }
    }
    else
    {
        if (menu_file_count <= 0)
        {
            menu_selected = 0;
            menu_window = 0;
            return;
        }

        menu_selected += direction;

        if (menu_selected < 0)
        {
            menu_selected = menu_file_count - 1;
        }

        if (menu_selected >= menu_file_count)
        {
            menu_selected = 0;
        }

        if (menu_selected < menu_window)
        {
            menu_window = menu_selected;
        }

        if (menu_selected >= menu_window + cap)
        {
            menu_window = menu_selected - cap + 1;
        }

        if (menu_window < 0)
        {
            menu_window = 0;
        }

        if (menu_window + cap > menu_file_count)
        {
            menu_window = menu_file_count - cap;

            if (menu_window < 0)
            {
                menu_window = 0;
            }
        }
    }
}

static int menu_wait_selection(void)
{
    while (1)
    {
        IWDG->KR = 0xAAAA;

        button_event_t ev = button_poll();

        if (ev == BTN_EVENT_SINGLE)
        {
            menu_move_selection(1);
            menu_draw();
        }
        else if (ev == BTN_EVENT_DOUBLE || ev == BTN_EVENT_LONG)
        {
            // -------------------------------------------------------------
            // СЛУЧАЙ 1: Выбран пункт "RECHECK SD CARD" (только для FLASH)
            // -------------------------------------------------------------
            if (media_get_source() == MEDIA_FLASH && menu_selected == MENU_INDEX_RESCAN)
            {
                menu_show_message("CHECKING SD...");
                for (volatile int j = 0; j < 2000000; j++) { IWDG->KR = 0xAAAA; }

                media_source_t new_src = media_force_sd_reinit();
                
                if (new_src == MEDIA_SD)
                {
                    // SD найдена! Сканируем файлы
                    menu_file_count = media_scan(menu_files, MEDIA_MAX_FILES);
                    
                    if (menu_file_count > 0)
                    {
                        // Переключаемся на SD
                        menu_selected = 0;
                        menu_window = 0;
                        
                        menu_show_message("SD READY");
                        for (volatile int j = 0; j < 2000000; j++) { IWDG->KR = 0xAAAA; }
                        
                        // Рисуем новое меню SD
                        menu_draw(); 
                        continue; 
                    }
                    else
                    {
                        // Карта есть, но файлов нет
                        menu_show_message("NO FILES ON SD");
                        for (volatile int j = 0; j < 2000000; j++) { IWDG->KR = 0xAAAA; }
                        
                        // Возвращаемся в меню Flash
                        menu_file_count = media_scan(menu_files, MEDIA_MAX_FILES); // Пересканируем Flash
                        menu_selected = 0;
                        menu_window = 0;
                        menu_draw();
                        continue;
                    }
                }
                else
                {
                    // Карты нет
                    menu_show_message("NO SD CARD");
                    for (volatile int j = 0; j < 2000000; j++) { IWDG->KR = 0xAAAA; }
                    
                    // Остаемся в меню Flash
                    menu_file_count = media_scan(menu_files, MEDIA_MAX_FILES);
                    menu_selected = 0;
                    menu_window = 0;
                    menu_draw();
                    continue;
                }
            }
            
            // -------------------------------------------------------------
            // СЛУЧАЙ 2: Обычный запуск файла
            // -------------------------------------------------------------
            else
            {
                if (menu_file_count > 0 && menu_selected != MENU_INDEX_RESCAN)
                {
                    return menu_selected; // Выходим из функции, чтобы запустить play_file
                }
                else if (menu_file_count <= 0)
                {
                    menu_show_message("EMPTY LIST");
                    for (volatile int j = 0; j < 2000000; j++) { IWDG->KR = 0xAAAA; }
                    menu_draw();
                }
            }
        }
    }
}

// ============================================================================
// PLAY ONE FILE WITH STALL DETECTION
// ============================================================================

static int play_file(int index)
{
    button_reset_state();

    if (media_open(index) != 0)
    {
        return -1;
    }

    VideoHeader header;

    int rd = media_read_at(0, &header, sizeof(VideoHeader));

    if (rd != (int)sizeof(VideoHeader))
    {
        media_close();
        return -2;
    }

    if (header.magic != FORMAT_MAGIC && header.magic != FORMAT_MAGIC_HQ)
    {
        media_close();
        return -3;
    }

    memcpy(video_title, header.title, 12);
    video_title[11] = '\0';

    g_total_frames = header.total_frames;
    g_audio_start_addr = header.audio_start;
    g_adpcm_max_samples = header.sample_count;
    g_wash_effect = header.wash;
    g_stats_enabled = header.stats;

    // Критично: старые BAPP-файлы всегда считаются ADPCM,
    // даже если в padding случайно оказался мусор.
    if (header.magic == FORMAT_MAGIC_HQ)
    {
        g_quality_flags = header.q_flags;

        /* Robust PCM width detection by actual audio section size.
           Prevents byte-stream desync (gargling/overload) when the
           header flag and the real audio data width disagree. */
        if (g_quality_flags & 0x01)
        {
            uint32_t fsize = menu_files[index].size;
            if (fsize > g_audio_start_addr)
            {
                uint32_t alen = fsize - g_audio_start_addr;
                if (alen == (uint32_t)g_adpcm_max_samples * 2u)
                {
                    g_quality_flags |= 0x04;            /* 16-bit PCM */
                }
                else
                {
                    g_quality_flags &= (uint8_t)~0x04;  /* default 8-bit PCM */
                }
            }
        }
    }
    else
    {
        g_quality_flags = 0;
    }

    /* Isolate audio domain per source: Flash=BAPP@8k ADPCM, SD=BAHQ@48k PCM16 */
    if (header.magic == FORMAT_MAGIC_HQ)
    {
        /* SD HQ: 48 kHz PCM16, large audio buffer, video read-ahead cache */
        g_audio_sample_rate = 48000u;
        g_audio_active_frames = 2048u;
        g_use_video_cache = 1;
    }
    else
    {
        /* Flash legacy: 8 kHz ADPCM, small audio buffer, direct frame reads */
        g_audio_sample_rate = 8000u;
        g_audio_active_frames = 512u;
        g_use_video_cache = 0;
    }

    g_frame_read_error = 0;

    {
        uint8_t is_sd_source = (media_get_source() == MEDIA_SD);
        g_use_index_cache = is_sd_source ? 1u : 0u;

        if (g_total_frames == 0)
        {
            media_close();
            return -4;
        }

        if (!g_use_index_cache)
        {
            /* Legacy FLASH path. */
            if (g_total_frames > MAX_FRAMES_FLASH)
            {
                media_close();
                return -4;
            }

            uint32_t index_bytes = g_total_frames * 4;

            rd = media_read_at(HEADER_SIZE, frame_addresses, index_bytes);

            if (rd != (int)index_bytes)
            {
                media_close();
                return -5;
            }
        }
        else
        {
            /* SD cached path. */
            index_cache_reset();

            diag_index_cache_misses = 0;
            diag_index_cache_load_max_cycles = 0;

            uint32_t dummy_addr = 0;

            if (!get_frame_address(0, &dummy_addr))
            {
                media_close();
                return -5;
            }

            /*
             * Minimal sanity check:
             * first frame must start before audio section.
             */
            if (dummy_addr >= g_audio_start_addr)
            {
                media_close();
                return -5;
            }
        }
    }

    if (media_audio_seek(g_audio_start_addr) != 0)
    {
        media_close();
        return -6;
    }

    adpcm_total = 0;
    adpcm_nib = 0;

    if (g_quality_flags & 0x01)
    {
        // PCM 8-bit: предиктор не нужен.
    }
    else
    {
        // ADPCM: первые 2 байта — начальный predictor.
        uint8_t adpcm_init[2];

        if (media_audio_read(adpcm_init, 2) != 2)
        {
            media_close();
            return -7;
        }

        adpcm_pred = (int16_t)((uint16_t)adpcm_init[0] |
                               ((uint16_t)adpcm_init[1] << 8));

        adpcm_idx = 0;
    }

    audio_cache_pos = 0;
    audio_cache_len = 0;

    memset((void *)audio_buf, 0, sizeof(audio_buf));

    fill_audio_half(0);
    fill_audio_half(1);

    video_clear_all();
    current_mode = MODE_PLAYER;

    char play_str[32];
    snprintf(play_str, sizeof(play_str), "PLAY %.12s", video_title);

    draw_text_advanced(frame_buf, play_str, 5, 104, 1);

    for (volatile int j = 0; j < 8000000; j++)
    {
        IWDG->KR = 0xAAAA;
    }

    if (g_wash_effect)
    {
        draw_text_advanced((uint8_t(*)[40])work_buf, play_str, 5, 104, 1);
    }

    video_cache_reset();
    decode_frame(0);

    if (g_frame_read_error)
    {
        media_close();
        video_clear_all();
        button_reset_state();
        return -99;
    }

    pending_buf = work_buf;

    total_samples = 0;
    audio_free_half = 2;   /* 2 = ни одна половина ещё не свободна */
    dma_irq_count = 0;

    stat_skipped = 0;
    stat_flash_errors = 0;
    stat_last_frame_tick = frame_counter;
    diag_audio_read_max = 0;
    diag_audio_fill_max = 0;
    diag_decode_max = 0;
    diag_decode_read_max = 0;
    diag_decode_parse_max = 0;
    diag_max_frame_bytes = 0;

    audio_req_cycle[0] = 0;
    audio_req_cycle[1] = 0;
    audio_fill_latency_max = 0;
    audio_req_overrun = 0;
    audio_service_total_max = 0;
    audio_dma_error_count = 0;
    uint8_t audio_started = 0;

    Audio_Init();
    audio_started = 1;

    uint32_t shown_frame = 0;
    int last_filled_half = 2;

    uint32_t fps_window_start = 0;
    uint32_t fps_window_frames = 0;
    uint32_t fps_display_x10 = 0;
    uint32_t last_stats_update = 0;

    uint32_t target = 0;
    uint32_t last_eff = 0xFFFFFFFF;

    int aborted = 0;
    int paused = 0;
    int read_error = 0;

    uint32_t paused_samples = 0;
    uint32_t pause_last_ts = total_samples;

    button_reset_state();

    char stats_line1[64];
    char stats_line2[64];

    stats_line1[0] = '\0';
    stats_line2[0] = '\0';

    while (1)
    {
        IWDG->KR = 0xAAAA;

        button_play_event_t pe = button_poll_playback();

        if (pe == BTN_PLAY_LONG)
        {
            aborted = 1;
            break;
        }

        if (pe == BTN_PLAY_SHORT)
        {
            paused = !paused;
            pause_last_ts = total_samples;
            last_eff = 0xFFFFFFFF;
        }

        if (paused)
        {
            uint32_t ts = total_samples;

            paused_samples += ts - pause_last_ts;
            pause_last_ts = ts;

            int fh = (int)audio_free_half;

            if ((fh == 0 || fh == 1) && fh != last_filled_half)
            {
                last_filled_half = fh;
                fill_audio_silence((uint8_t)fh);
            }

            continue;
        }

        uint32_t ts = total_samples;
        uint32_t eff = ts - paused_samples;

        if (eff != last_eff)
        {
            last_eff = eff;

            target = (uint32_t)(((uint64_t)eff * g_total_frames) /
                                g_adpcm_max_samples);

            if (target >= g_total_frames)
            {
                target = g_total_frames - 1;
            }
        }

        while (shown_frame < target)
        {
            pe = button_poll_playback();

            if (pe == BTN_PLAY_LONG)
            {
                aborted = 1;
                break;
            }

            if (pe == BTN_PLAY_SHORT)
            {
                paused = 1;
                pause_last_ts = total_samples;
                last_eff = 0xFFFFFFFF;
                break;
            }

            fps_window_frames++;

            int free_half = (int)audio_free_half;

            if ((free_half == 0 || free_half == 1) && free_half != last_filled_half)
            {
                last_filled_half = free_half;
                fill_audio_half((uint8_t)free_half);
            }

            while (pending_buf)
            {
                IWDG->KR = 0xAAAA;

                int fh = (int)audio_free_half;

                if ((fh == 0 || fh == 1) && fh != last_filled_half)
                {
                    last_filled_half = fh;
                    fill_audio_half((uint8_t)fh);
                }
            }

            const uint8_t (*src_buf)[40] = (const uint8_t (*)[40])disp_buf;
            memcpy(work_buf, src_buf, sizeof(fb2));

            shown_frame++;

            decode_frame(shown_frame);

            if (g_frame_read_error)
            {
                read_error = 1;
                break;
            }

            if (g_stats_enabled)
            {
                if (frame_counter - fps_window_start >= 120)
                {
                    fps_display_x10 = fps_window_frames * 10;
                    fps_window_start = frame_counter;
                    fps_window_frames = 0;
                }

                if (frame_counter - last_stats_update >= 120)
                {
                    last_stats_update = frame_counter;

                    if (target > shown_frame + 1)
                    {
                        stat_skipped += (target - shown_frame - 1);
                    }

                    uint32_t d_us   = diag_decode_max / 168u;
                    uint32_t dr_us  = diag_decode_read_max / 168u;
                    uint32_t ic     = diag_index_cache_misses;
                    uint32_t il_us  = diag_index_cache_load_max_cycles / 168u;
                    uint32_t mf     = diag_max_frame_bytes;

                    snprintf(stats_line1,
                             sizeof(stats_line1),
                             "F:%lu.%lu S:%lu IC:%lu IL:%lu",
                             (unsigned long)(fps_display_x10 / 10),
                             (unsigned long)(fps_display_x10 % 10),
                             (unsigned long)stat_skipped,
                             (unsigned long)ic,
                             (unsigned long)il_us);

                    snprintf(stats_line2,
                             sizeof(stats_line2),
                             "D:%lu DR:%lu O:%lu E:%lu M:%lu",
                             (unsigned long)d_us,
                             (unsigned long)dr_us,
                             (unsigned long)audio_req_overrun,
                             (unsigned long)audio_dma_error_count,
                             (unsigned long)mf);

                    memset(work_buf[208], 0, 16 * 40);
                    memset(work_buf[224], 0, 16 * 40);

                    draw_text_advanced((uint8_t(*)[40])work_buf, stats_line1, 5, 208, 0);
                    draw_text_advanced((uint8_t(*)[40])work_buf, stats_line2, 5, 224, 0);

                    /*
                     * Глобальные максимумы НЕ сбрасываем в цикле.
                     * Сброс только при старте трека.
                     */
                }
            }

            pending_buf = work_buf;
            IWDG->KR = 0xAAAA;
        }

        if (aborted || read_error)
        {
            break;
        }

        if (paused)
        {
            continue;
        }

        int free_half = (int)audio_free_half;

        if ((free_half == 0 || free_half == 1) && free_half != last_filled_half)
        {
            last_filled_half = free_half;
            fill_audio_half((uint8_t)free_half);
        }

        uint32_t eff2 = total_samples - paused_samples;

        if (shown_frame >= g_total_frames - 1 && eff2 >= g_adpcm_max_samples)
        {
            while (pending_buf)
            {
                IWDG->KR = 0xAAAA;

                int fh = (int)audio_free_half;

                if ((fh == 0 || fh == 1) && fh != last_filled_half)
                {
                    last_filled_half = fh;
                    fill_audio_silence((uint8_t)fh);
                }
            }

            break;
        }
    }

    if (audio_started)
    {
        Audio_Stop();
    }

    media_close();
    video_clear_all();
    button_reset_state();

    if (read_error)
    {
        return -99;
    }

    return aborted ? 1 : 0;
}

// ============================================================================
// ПЛЕЕР: главный цикл
// ============================================================================

void player_main(void)
{
    current_mode = MODE_PLAYER;

    USART1_Init();
    button_init();

    for (int i = 0; i < VISIBLE_LINES; i++)
    {
        player_line_map[i] = (uint16_t)((i * 240) / VISIBLE_LINES);
    }

    memset(frame_buf, 0, sizeof(frame_buf));
    msg_y = 0;

    print_post_line("ROM BIOS V1.04 FOR CORTEX M4", 4500000);
    print_post_line("COPYLEFT N1CK@Z0T, 2026", 4500000);
    print_post_line("411 R1GH7S PWN3D", 4500000);
    print_post_line(" ", 500000);

    uint16_t internal_flash_size = *(volatile uint16_t*)(0x1FFF7A22);
    char flash_str[] = "INT FLASH 1024 KB OK";

    if (internal_flash_size == 512)
    {
        flash_str[10] = '5';
        flash_str[11] = '1';
        flash_str[12] = '2';
    }

    print_post_line(flash_str, 5000000);

    uint32_t uid0 = *(volatile uint32_t*)(0x1FFF7A10);
    char uid_str[] = "MCU UNIQUE ID 00000000";

    for (int i = 0; i < 8; i++)
    {
        uint8_t nibble = (uid0 >> (i * 4)) & 0x0F;
        uid_str[14 + (7 - i)] = (nibble < 10) ? ('0' + nibble) : ('A' + (nibble - 10));
    }

    print_post_line(uid_str, 6000000);

    char pcm_addr_str[] = "PCM BUF ADDR 0x20000000";
    uint32_t pcm_ptr = (uint32_t)audio_buf;

    for (int i = 0; i < 8; i++)
    {
        uint8_t nibble = (pcm_ptr >> (i * 4)) & 0x0F;
        pcm_addr_str[15 + (7 - i)] = (nibble < 10) ? ('0' + nibble) : ('A' + (nibble - 10));
    }

    print_post_line(pcm_addr_str, 5000000);

    print_post_line("BASE RAM 000 KB OK", 0);

    for (int mem = 32; mem <= 192; mem += 32)
    {
        char mem_str[32];
        snprintf(mem_str, sizeof(mem_str), "BASE RAM %03d KB OK", mem);
        post_update_last(mem_str);

        for (volatile int j = 0; j < 2500000; j++)
        {
            if (j % 100000 == 0)
            {
                IWDG->KR = 0xAAAA;
            }
        }
    }

    print_post_line("KEYBOARD CONTROLLER NOT FOUND", 3000000);

    // ========================================================================
    // MEDIA INIT
    // ========================================================================

    print_post_line("INITIALIZING MEDIA...", 0);

    media_source_t src = media_init();

    if (src == MEDIA_NONE)
    {
        post_update_last("MEDIA INIT FAILED!");

        for (volatile int j = 0; j < 100000000; j++)
        {
            IWDG->KR = 0xAAAA;
        }

        while (1)
        {
            IWDG->KR = 0xAAAA;
        }
    }

    char src_str[40];

    if (src == MEDIA_SD)
    {
        snprintf(src_str, sizeof(src_str), "MEDIA: SD CARD OK");
    }
    else if (src == MEDIA_FLASH)
    {
        snprintf(src_str, sizeof(src_str), "MEDIA: SPI FLASH OK");
    }
    else
    {
        snprintf(src_str, sizeof(src_str), "MEDIA: UNKNOWN");
    }

    post_update_last(src_str);

    for (volatile int j = 0; j < 3000000; j++)
    {
        IWDG->KR = 0xAAAA;
    }

    // ========================================================================
    // SCAN FILES
    // ========================================================================

    print_post_line("SCANNING FILES...", 0);

    menu_file_count = media_scan(menu_files, MEDIA_MAX_FILES);

    if (menu_file_count <= 0)
    {
        post_update_last("NO FILES FOUND!");

        for (volatile int j = 0; j < 100000000; j++)
        {
            IWDG->KR = 0xAAAA;
        }

        while (1)
        {
            IWDG->KR = 0xAAAA;
        }
    }

    char found_str[48];
    snprintf(found_str, sizeof(found_str), "FILES: %d", menu_file_count);
    post_update_last(found_str);

    for (volatile int j = 0; j < 3000000; j++)
    {
        IWDG->KR = 0xAAAA;
    }

    menu_selected = 0;
    menu_window = 0;

    // ========================================================================
    // MENU LOOP
    // ========================================================================

    while (1)
    {
        menu_draw();

        int selected = menu_wait_selection();

        int res = play_file(selected);

        if (res < 0)
        {
            if (media_get_source() == MEDIA_SD)
            {
                media_switch_to_flash();

                menu_file_count = media_scan(menu_files, MEDIA_MAX_FILES);
                menu_selected = 0;
                menu_window = 0;

                if (res == -99)
                {
                    menu_show_message("CARD LOST");
                }
                else
                {
                    menu_show_message("FILE ERROR");
                }

                for (volatile int j = 0; j < 4000000; j++)
                {
                    IWDG->KR = 0xAAAA;
                }
            }
            else
            {
                menu_show_message("FLASH ERROR");

                for (volatile int j = 0; j < 4000000; j++)
                {
                    IWDG->KR = 0xAAAA;
                }
            }
        }
        else if (res == 0)
        {
            menu_show_message("FINISHED");

            for (volatile int j = 0; j < 3000000; j++)
            {
                IWDG->KR = 0xAAAA;
            }
        }
        else
        {
            // res == 1: пользователь вышел в меню долгим нажатием.
            // Просто возвращаемся в начало цикла.
        }
    }
}
// ============================================================================
// ТОЧКА ВХОДА
// ============================================================================
int main(void) 
{
    IWDG->KR = 0x5555;
    IWDG->PR = 6;
    IWDG->RLR = 0xFFF;
    IWDG->KR = 0xAAAA;
    
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER &= ~(3U << (PIN_MODE * 2));
    GPIOA->PUPDR = (GPIOA->PUPDR & ~(3U << (PIN_MODE * 2))) | (1U << (PIN_MODE * 2));
    for (volatile int i = 0; i < 10000; i++);
    
    uint8_t mode = (GPIOA->IDR & (1U << PIN_MODE)) ? MODE_TERMINAL : MODE_PLAYER;
    
    SystemClock_Config();
    dwt_init();

    /* CCM не обнуляется startup-кодом (в отличие от .bss в основной RAM).
       TIM4 стартует в enable_video() и сразу читает disp_buf,
       поэтому видеобуферы надо обнулить ДО включения таймера. */
    memset(frame_buf, 0, sizeof(frame_buf));
    memset(fb2, 0, sizeof(fb2));

    disp_buf = frame_buf;
    work_buf = fb2;
    pending_buf = 0;
    enable_video();
    
    if (mode == MODE_TERMINAL) {
        terminal_main();
    } else {
        player_main();
    }
    
    while (1);
}
