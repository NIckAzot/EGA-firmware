#include "player_engine.h"
#include "display.h"
#include "media.h"
#include "stm32f4xx.h"
#include <string.h>
#include <stdint.h>
#include <stdio.h>

/* Owned by unified_main, live in CCM. */
extern volatile uint32_t frame_counter;
extern volatile uint16_t current_line;

// ============================================================================
// CONFIGURATION
// ============================================================================

#define FORMAT_MAGIC        0x42415050
#define FORMAT_MAGIC_HQ     0x42415051
#define MAX_FRAMES_FLASH    10000
#define HEADER_SIZE         32
#define INDEX_CACHE_ENTRIES 512
#define FB_H                350
#define COLS                40

/* Source video is 30 tile rows * 8 = 240 lines; canvas is 350. */
#define SRC_ROWS            240

/*
 * 4096, not 2048. At 2048 the half period is 21.3 ms, but two catch-up
 * decodes back to back can span 2 x 14.24 = 28.5 ms, which caused one
 * audio overrun per full Bad Apple playback. 4096 gives a 42.7 ms half
 * period and 14 ms of margin. Video stays slaved to total_samples, so
 * A/V sync is unaffected; only the common latency grows.
 */
#define AUDIO_BUF_MAX_FRAMES 4096

/* Must match unified_main.c: visible lines end here, blanking begins. */
#define VSYNC_START          350

// ============================================================================
// STATE
// ============================================================================

static int engine_open = 0;
static int engine_failed = 0;
static int engine_paused = 0;
static char engine_error_msg[64] = {0};

static uint32_t g_total_frames = 0;
static uint32_t g_audio_start_addr = 0;
static uint32_t g_adpcm_max_samples = 0;
static uint8_t  g_quality_flags = 0;
static uint8_t  g_use_video_cache = 0;
static volatile uint8_t g_frame_read_error = 0;

static uint32_t g_audio_sample_rate = 8000;
static uint32_t g_audio_active_frames = 512;

/*
 * Flash uses the full frame index table; SD uses the read-ahead video cache.
 * g_use_index_cache selects the path, so the two are never live together
 * and can share storage. Costs 0 extra SRAM.
 */
static union {
    uint32_t flash_index[MAX_FRAMES_FLASH];
        /*
     * 16384, paired with AUDIO_BUF_MAX_FRAMES 4096. Measured matrix:
     *   cache  8192 + audio 2048 -> T 14.2 ms, O=1, visible scanlines
     *   cache 16384 + audio 2048 -> T 17.4 ms, O=1, visible scanlines
     *   cache  8192 + audio 4096 -> T 13.9 ms, O=1, visible scanlines
     *   cache 16384 + audio 4096 -> T 18.0 ms, O=0, clean image
     *
     * With 8192 the largest frame (13181 B) BYPASSES the cache, leaving it
     * stale, so the next small frame re-reads 8192 B: redundant traffic and
     * more total time in the DMA wait loop, which is what shakes the image.
     * With 16384 every frame is served by sequential read-ahead. The single
     * call is longer, but the 42.7 ms audio half period absorbs it.
     *
     * Free in RAM: the union is 40000 bytes because of flash_index[10000].
     */
    uint8_t  video_cache[16384];
} mm_scratch __attribute__((aligned(4)));

#define frame_addresses (mm_scratch.flash_index)
#define video_cache     (mm_scratch.video_cache)

static uint32_t video_cache_start = 0;
static uint32_t video_cache_end = 0;

/*
 * This table is read twice per tile row in the hottest loop of the decoder.
 * It MUST live in CCM: DMA cannot reach CCM, and the CPU has a dedicated
 * path to it, so these loads never arbitrate with DMA1/DMA2 on SRAM.
 * In SRAM they stalled the in-flight load and delayed TIM4 entry, which
 * brought the horizontal jitter back even though the decode got faster.
 */
static uint16_t row_ofs[SRC_ROWS + 1] __attribute__((section(".ccmram"), aligned(4)));
static uint8_t  row_ofs_ready = 0;

static void row_map_init(void)
{
    if (row_ofs_ready) return;

    for (uint32_t i = 0; i <= SRC_ROWS; i++)
    {
        row_ofs[i] = (uint16_t)((i * FB_H) / SRC_ROWS);
    }

    row_ofs_ready = 1;
}

static uint32_t index_cache[INDEX_CACHE_ENTRIES] __attribute__((aligned(4)));
static uint32_t index_cache_first = 0xFFFFFFFFu;
static uint32_t index_cache_count = 0;
static uint8_t  g_use_index_cache = 0;

static uint8_t frame_decode_buffer[16384];

static uint32_t shown_frame = 0;
static uint32_t last_shown_frame = 0xFFFFFFFF;
static int current_file_index = -1;
static uint8_t (*last_buf)[40];
static uint32_t last_publish_fc;

/* ---- audio: DMA buffers MUST be in regular SRAM, never CCM ---- */
static volatile uint32_t audio_buf[AUDIO_BUF_MAX_FRAMES];
static uint8_t  audio_cache[2048];
static uint32_t audio_cache_pos = 0;
static uint32_t audio_cache_len = 0;

static volatile uint32_t total_samples = 0;
static volatile uint8_t  audio_free_half = 2;      /* 2 = nothing free yet */
static volatile uint8_t  audio_half_pending[2] = {0, 0};
static int last_filled_half = 2;

static uint32_t paused_samples = 0;
static uint32_t pause_last_ts = 0;

static int32_t  adpcm_pred = 0;
static int32_t  adpcm_idx = 0;
static uint8_t  adpcm_nib = 0;
static uint8_t  adpcm_byte = 0;
static uint32_t adpcm_total = 0;

static uint8_t  audio_started = 0;
static volatile uint32_t audio_overrun = 0;
static volatile uint32_t audio_dma_errors = 0;

/* Session diagnostics: never reset, so we see the worst case. */
static volatile uint32_t diag_max_frame_bytes = 0;
static volatile uint32_t diag_decode_max_us = 0;
static volatile uint32_t diag_truncated = 0;
static uint8_t dwt_ready = 0;

static void dwt_init(void)
{
    if (dwt_ready) return;
    CoreDebug->DEMCR |= (1UL << 24);
    DWT->CYCCNT = 0;
    DWT->CTRL |= 1UL;
    dwt_ready = 1;
}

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

// ============================================================================
// INDEX CACHE
// ============================================================================

static void index_cache_reset(void)
{
    index_cache_first = 0xFFFFFFFFu;
    index_cache_count = 0;
}

static int index_cache_load_block(uint32_t first)
{
    if (first >= g_total_frames) return 0;

    uint32_t remaining = g_total_frames - first;
    uint32_t n = (remaining < INDEX_CACHE_ENTRIES) ? remaining : INDEX_CACHE_ENTRIES;

    uint32_t offset = HEADER_SIZE + first * 4u;
    uint32_t len = n * 4u;

    int rd = media_read_at(offset, index_cache, len);
    if (rd != (int)len)
    {
        index_cache_first = 0xFFFFFFFFu;
        index_cache_count = 0;
        return 0;
    }

    index_cache_first = first;
    index_cache_count = n;
    return 1;
}

static int get_frame_address(uint32_t idx, uint32_t *addr)
{
    if (addr == 0) return 0;

    if (!g_use_index_cache)
    {
        if (idx >= MAX_FRAMES_FLASH) return 0;
        *addr = frame_addresses[idx];
        return 1;
    }

    if (idx >= g_total_frames) return 0;

    if (index_cache_first != 0xFFFFFFFFu &&
        idx >= index_cache_first &&
        idx < index_cache_first + index_cache_count)
    {
        *addr = index_cache[idx - index_cache_first];
        return 1;
    }

    uint32_t block = (idx / INDEX_CACHE_ENTRIES) * INDEX_CACHE_ENTRIES;
    if (!index_cache_load_block(block)) return 0;

    *addr = index_cache[idx - block];
    return 1;
}

// ============================================================================
// VIDEO READ-AHEAD CACHE (SD HQ)
// ============================================================================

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


// ============================================================================
// FRAME DECODE (with 240 -> 350 vertical upscale)
// ============================================================================

static void decode_frame_into(uint8_t dst[FB_H][COLS], uint32_t idx)
{
    uint32_t cur_addr = 0;
    uint32_t next_addr = 0;

    row_map_init();

    if (!get_frame_address(idx, &cur_addr)) { g_frame_read_error = 1; return; }

    if (idx + 1 < g_total_frames)
    {
        if (!get_frame_address(idx + 1, &next_addr)) { g_frame_read_error = 1; return; }
    }
    else
    {
        next_addr = g_audio_start_addr;
    }

    if (next_addr <= cur_addr) { g_frame_read_error = 1; return; }

    uint32_t raw_bytes = next_addr - cur_addr;

    if (raw_bytes > diag_max_frame_bytes) diag_max_frame_bytes = raw_bytes;

    uint32_t bytes_to_read = raw_bytes;
    if (bytes_to_read > sizeof(frame_decode_buffer))
    {
        /* Truncation would draw a partial frame: count it explicitly. */
        diag_truncated++;
        bytes_to_read = sizeof(frame_decode_buffer);
    }

    uint8_t read_failed = 0;

    if (g_use_video_cache)
    {
        if (!video_cache_copy(cur_addr, frame_decode_buffer, bytes_to_read))
        {
            int rd = media_read_at(cur_addr, frame_decode_buffer, bytes_to_read);
            if (rd <= 0 || rd != (int)bytes_to_read) read_failed = 1;
        }
    }
    else
    {
        int rd = media_read_at(cur_addr, frame_decode_buffer, bytes_to_read);
        if (rd <= 0 || rd != (int)bytes_to_read) read_failed = 1;
    }

    if (read_failed) { g_frame_read_error = 1; return; }

    uint8_t *ptr = frame_decode_buffer;
    uint8_t *end = frame_decode_buffer + bytes_to_read;

    /*
     * Bounds: a tile is 2 bytes of index, 1 mask byte, then one byte per set
     * bit, so up to 11. A truncated or foreign .bin could otherwise walk the
     * pointer past the buffer. Check the whole tile before consuming it and
     * stop at a short one: the frame is already partial, and diag_truncated
     * makes it visible in the statistics instead of drawing garbage.
     */
    while (ptr + 3 <= end)
    {
        uint16_t ti = *(uint16_t*)ptr;
        if (ti == 0xFFFF) break;

        uint8_t m = ptr[2];

        /* Two nibble lookups instead of an 8-iteration loop: this runs per
           tile, up to 1200 times per frame, so the loop version added ~230 us
           of decode time. */
        static const uint8_t pop4[16] = {0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4};
        uint32_t need = 3u + pop4[m & 0x0Fu] + pop4[m >> 4];
        if (ptr + need > end) { diag_truncated++; break; }

        ptr += 3;
        uint32_t tx = ti % 40;
        uint32_t ty = ti / 40;
        uint32_t base = ty * 8;

        if (base + 7 < SRC_ROWS)
        {
            for (int r = 0; r < 8; r++)
            {
                if (m & (1 << r))
                {
                    uint8_t  v  = *ptr++;
                    uint32_t sy = base + (uint32_t)r;
                    uint32_t d0 = row_ofs[sy];

                    dst[d0][tx] = v;
                    if (row_ofs[sy + 1u] > d0 + 1u)
                    {
                        dst[d0 + 1u][tx] = v;
                    }
                }
            }
        }
        else
        {
            for (int r = 0; r < 8; r++) if (m & (1 << r)) ptr++;
        }
    }
}

// ============================================================================
// AUDIO
// ============================================================================

/*
 * PLLI2S bring-up. Kept OUT of SystemClock_Config on purpose: that function
 * is proven for video timing and must not be touched.
 *
 * HSE 8 MHz / PLLM 8 = 1 MHz -> N=258 -> 258 MHz VCO -> R=3 -> 86 MHz I2SCLK.
 * Same values as the proven SD_player firmware.
 */
static void audio_clock_init(void)
{
    RCC->CR &= ~RCC_CR_PLLI2SON;
    while (RCC->CR & RCC_CR_PLLI2SRDY) { IWDG->KR = 0xAAAA; }

    RCC->PLLI2SCFGR = (258u << 6) | (3u << 28);
    RCC->CFGR &= ~RCC_CFGR_I2SSRC;          /* I2S clock from PLLI2S */

    RCC->CR |= RCC_CR_PLLI2SON;
    while (!(RCC->CR & RCC_CR_PLLI2SRDY)) { IWDG->KR = 0xAAAA; }
}

static void Audio_Init(void)
{
    audio_clock_init();

    RCC->APB1ENR |= RCC_APB1ENR_SPI2EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA1EN | RCC_AHB1ENR_GPIOBEN;

    /* PB12 = I2S2_WS, PB13 = I2S2_CK, PB15 = I2S2_SD */
    GPIOB->MODER = (GPIOB->MODER & ~(3U<<(12*2))) | (2U<<(12*2));
    GPIOB->OSPEEDR |= (3U<<(12*2));
    GPIOB->PUPDR &= ~(3U<<(12*2));
    GPIOB->AFR[1] = (GPIOB->AFR[1] & ~(0xFU<<((12-8)*4))) | (5U<<((12-8)*4));

    GPIOB->MODER = (GPIOB->MODER & ~(3U<<(13*2))) | (2U<<(13*2));
    GPIOB->OSPEEDR |= (3U<<(13*2));
    GPIOB->PUPDR &= ~(3U<<(13*2));
    GPIOB->AFR[1] = (GPIOB->AFR[1] & ~(0xFU<<((13-8)*4))) | (5U<<((13-8)*4));

    GPIOB->MODER = (GPIOB->MODER & ~(3U<<(15*2))) | (2U<<(15*2));
    GPIOB->OSPEEDR |= (3U<<(15*2));
    GPIOB->PUPDR &= ~(3U<<(15*2));
    GPIOB->AFR[1] = (GPIOB->AFR[1] & ~(0xFU<<((15-8)*4))) | (5U<<((15-8)*4));

    SPI2->CR1 &= ~SPI_CR1_SPE;
    SPI2->I2SCFGR = 0;
    SPI2->I2SPR = 0;

    uint32_t i2spr = (g_audio_sample_rate >= 48000u) ? 28u : 168u;
    SPI2->I2SPR = (0u << 8) | i2spr;
    SPI2->I2SCFGR = (1U<<11) | (2U<<8);

    DMA1_Stream4->CR &= ~DMA_SxCR_EN;
    while (DMA1_Stream4->CR & DMA_SxCR_EN) { IWDG->KR = 0xAAAA; }

    DMA1->HIFCR = DMA_HIFCR_CTCIF4 | DMA_HIFCR_CHTIF4 |
                  DMA_HIFCR_CTEIF4 | DMA_HIFCR_CDMEIF4 | DMA_HIFCR_CFEIF4;

    DMA1_Stream4->PAR  = (uint32_t)&SPI2->DR;
    DMA1_Stream4->M0AR = (uint32_t)audio_buf;
    DMA1_Stream4->NDTR = g_audio_active_frames * 2u;

    DMA1_Stream4->CR = (0U<<25) | (2U<<16) | (2U<<13) |
                       (1U<<11) | (1U<<10) | (1U<<8) |
                       (1U<<6)  | (1U<<2);

    DMA1_Stream4->FCR = DMA_SxFCR_DMDIS | (3U << 0);
    DMA1_Stream4->CR |= (1U<<4) | (1U<<3);

    /* TIM4 is priority 0; audio must never preempt the scanout. */
    NVIC_SetPriority(DMA1_Stream4_IRQn, 1);
    NVIC->ISER[0] |= (1U << 15);

    SPI2->CR2 |= SPI_CR2_TXDMAEN;
    DMA1_Stream4->CR |= DMA_SxCR_EN;

    SPI2->I2SCFGR |= (1U << 10);
    SPI2->CR1 |= SPI_CR1_SPE;
}

static void Audio_Stop(void)
{
    SPI2->CR1 &= ~SPI_CR1_SPE;
    SPI2->I2SCFGR &= ~(1U << 10);

    DMA1_Stream4->CR &= ~DMA_SxCR_EN;
    while (DMA1_Stream4->CR & DMA_SxCR_EN) { IWDG->KR = 0xAAAA; }

    DMA1->HIFCR = DMA_HIFCR_CTCIF4 | DMA_HIFCR_CHTIF4 |
                  DMA_HIFCR_CTEIF4 | DMA_HIFCR_CDMEIF4 | DMA_HIFCR_CFEIF4;

    NVIC->ICER[0] |= (1U << 15);
}

void DMA1_Stream4_IRQHandler(void)
{
    uint32_t half_frames = g_audio_active_frames / 2u;

    if (DMA1->HISR & DMA_HISR_HTIF4)
    {
        DMA1->HIFCR = DMA_HIFCR_CHTIF4;
        if (audio_half_pending[0]) audio_overrun++;
        audio_half_pending[0] = 1;
        audio_free_half = 0;
        total_samples += half_frames;
    }

    if (DMA1->HISR & DMA_HISR_TCIF4)
    {
        DMA1->HIFCR = DMA_HIFCR_CTCIF4;
        if (audio_half_pending[1]) audio_overrun++;
        audio_half_pending[1] = 1;
        audio_free_half = 1;
        total_samples += half_frames;
    }

    if (DMA1->HISR & (DMA_HISR_TEIF4 | DMA_HISR_FEIF4))
    {
        DMA1->HIFCR = DMA_HIFCR_CTEIF4 | DMA_HIFCR_CFEIF4;
        audio_dma_errors++;
    }
}

static int16_t adpcm_decode(uint8_t nib)
{
    int32_t step = step_table[adpcm_idx];
    int32_t diff = step >> 3;
    if (nib & 4) diff += step;
    if (nib & 2) diff += step >> 1;
    if (nib & 1) diff += step >> 2;
    if (nib & 8) diff = -diff;

    adpcm_pred += diff;
    if (adpcm_pred > 32767)  adpcm_pred = 32767;
    if (adpcm_pred < -32768) adpcm_pred = -32768;

    adpcm_idx += index_table[nib];
    if (adpcm_idx < 0)  adpcm_idx = 0;
    if (adpcm_idx > 88) adpcm_idx = 88;

    return (int16_t)adpcm_pred;
}

static uint8_t get_audio_byte(void)
{
    if (audio_cache_pos >= audio_cache_len)
    {
        int rd = media_audio_read(audio_cache, sizeof(audio_cache));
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

static void fill_audio_silence(uint8_t half)
{
    audio_half_pending[half] = 0;

    uint32_t half_frames = g_audio_active_frames / 2u;
    volatile uint32_t *buf = &audio_buf[half * half_frames];
    for (uint32_t i = 0; i < half_frames; i++) buf[i] = 0;
}

static void fill_audio_half(uint8_t half)
{
    audio_half_pending[half] = 0;

    uint32_t half_frames = g_audio_active_frames / 2u;
    volatile uint32_t *buf = &audio_buf[half * half_frames];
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
                else buf[i] = 0;
            }
        }
        else
        {
            /* 8-bit unsigned PCM, 128 = silence */
            for (int i = 0; i < frames_to_fill; i++)
            {
                if (adpcm_total < g_adpcm_max_samples)
                {
                    uint8_t raw = get_audio_byte();
                    int16_t s = ((int16_t)raw - 128) << 8;
                    s = s >> 1;
                    buf[i] = ((uint32_t)(uint16_t)s << 16) | (uint16_t)s;
                    adpcm_total++;
                }
                else buf[i] = 0;
            }
        }
    }
    else
    {
        /* IMA ADPCM (legacy Flash) */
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
}

/*
 * Fill a free audio half immediately.
 *
 * Blanking-only gating was tried and rejected: SD frame decode can exceed
 * the 21.3 ms half period, so waiting for blanking caused underrun clicks.
 * The jitter this creates is addressed by moving the stack to CCM instead,
 * which makes the scanout ISR immune to SRAM arbitration entirely.
 */
static void audio_service(int silent)
{
    int fh = (int)audio_free_half;
    if ((fh == 0 || fh == 1) && fh != last_filled_half)
    {
        last_filled_half = fh;
        if (silent) fill_audio_silence((uint8_t)fh);
        else        fill_audio_half((uint8_t)fh);
    }
}

// ============================================================================
// HEADER
// ============================================================================

typedef struct {
    uint32_t magic;
    char title[12];
    uint32_t total_frames;
    uint32_t audio_start;
    uint32_t sample_count;
    uint8_t wash;
    uint8_t stats;
    uint8_t q_flags;
    uint8_t padding;
} VideoHeader;

// ============================================================================
// PUBLIC API
// ============================================================================

int player_engine_open(media_source_t source, int file_index, uint32_t file_size)
{
    dwt_init();

    if (engine_open) player_engine_close();

    engine_failed = 0;
    engine_error_msg[0] = '\0';

    if (media_open(file_index) != 0)
    {
        snprintf(engine_error_msg, sizeof engine_error_msg, "MEDIA_OPEN_FAIL");
        engine_failed = 1;
        return PLAYER_ENGINE_ERROR;
    }

    VideoHeader header;
    int rd = media_read_at(0, &header, sizeof header);
    if (rd != (int)sizeof header ||
        (header.magic != FORMAT_MAGIC && header.magic != FORMAT_MAGIC_HQ))
    {
        media_close();
        snprintf(engine_error_msg, sizeof engine_error_msg, "BAD_HEADER");
        engine_failed = 1;
        return PLAYER_ENGINE_ERROR;
    }

    g_total_frames      = header.total_frames;
    g_audio_start_addr  = header.audio_start;
    g_adpcm_max_samples = header.sample_count;

    if (header.magic == FORMAT_MAGIC_HQ)
    {
        g_quality_flags = header.q_flags;

        /* Robust PCM width detection by real audio section size. */
        if ((g_quality_flags & 0x01) && file_size > g_audio_start_addr)
        {
            uint32_t alen = file_size - g_audio_start_addr;
            if (alen == g_adpcm_max_samples * 2u) g_quality_flags |= 0x04;
            else                                  g_quality_flags &= (uint8_t)~0x04;
        }

        g_audio_sample_rate   = 48000u;
        g_audio_active_frames = 4096u;
        g_use_video_cache     = 1;   /* read-ahead: far fewer SDIO transactions */
    }
    else
    {
        g_quality_flags       = 0;
        g_audio_sample_rate   = 8000u;
        g_audio_active_frames = 512u;
        g_use_video_cache     = 0;
    }

    g_frame_read_error = 0;
    g_use_index_cache = (source == MEDIA_SD) ? 1u : 0u;
    video_cache_reset();

    if (g_total_frames == 0)
    {
        media_close();
        snprintf(engine_error_msg, sizeof engine_error_msg, "ZERO_FRAMES");
        engine_failed = 1;
        return PLAYER_ENGINE_ERROR;
    }

    if (!g_use_index_cache)
    {
        if (g_total_frames > MAX_FRAMES_FLASH)
        {
            media_close();
            snprintf(engine_error_msg, sizeof engine_error_msg, "TOO_MANY_FRAMES");
            engine_failed = 1;
            return PLAYER_ENGINE_ERROR;
        }

        uint32_t index_bytes = g_total_frames * 4u;
        rd = media_read_at(HEADER_SIZE, frame_addresses, index_bytes);
        if (rd != (int)index_bytes)
        {
            media_close();
            snprintf(engine_error_msg, sizeof engine_error_msg, "INDEX_READ_FAIL");
            engine_failed = 1;
            return PLAYER_ENGINE_ERROR;
        }
    }
    else
    {
        index_cache_reset();
        uint32_t a0 = 0;
        if (!get_frame_address(0, &a0) || a0 >= g_audio_start_addr)
        {
            media_close();
            snprintf(engine_error_msg, sizeof engine_error_msg, "FRAME0_FAIL");
            engine_failed = 1;
            return PLAYER_ENGINE_ERROR;
        }
    }

    /* ---- audio bring-up ---- */
    adpcm_total = 0;
    adpcm_nib   = 0;
    adpcm_idx   = 0;
    adpcm_pred  = 0;

    if (g_adpcm_max_samples > 0)
    {
        if (media_audio_seek(g_audio_start_addr) != 0)
        {
            media_close();
            snprintf(engine_error_msg, sizeof engine_error_msg, "AUDIO_SEEK_FAIL");
            engine_failed = 1;
            return PLAYER_ENGINE_ERROR;
        }

        if (!(g_quality_flags & 0x01))
        {
            uint8_t init2[2];
            if (media_audio_read(init2, 2) != 2)
            {
                media_close();
                snprintf(engine_error_msg, sizeof engine_error_msg, "ADPCM_INIT_FAIL");
                engine_failed = 1;
                return PLAYER_ENGINE_ERROR;
            }
            adpcm_pred = (int16_t)((uint16_t)init2[0] | ((uint16_t)init2[1] << 8));
        }
    }

    audio_cache_pos = 0;
    audio_cache_len = 0;
    memset((void *)audio_buf, 0, sizeof audio_buf);

    total_samples      = 0;
    paused_samples     = 0;
    pause_last_ts      = 0;
    audio_free_half    = 2;
    last_filled_half   = 2;
    audio_half_pending[0] = 0;
    audio_half_pending[1] = 0;
    audio_overrun      = 0;
    audio_dma_errors   = 0;
    engine_paused      = 0;

    if (g_adpcm_max_samples > 0)
    {
        fill_audio_half(0);
        fill_audio_half(1);
        Audio_Init();
        audio_started = 1;
    }
    else
    {
        audio_started = 0;
    }

    engine_open = 1;
    shown_frame = 0;
    last_shown_frame = 0xFFFFFFFF;
    current_file_index = file_index;
    last_buf = 0;
    last_publish_fc = 0;

    return PLAYER_ENGINE_OK;
}

int player_engine_service(void)
{
    if (!engine_open) return PLAYER_ENGINE_ERROR;

    uint32_t ts = total_samples;

    if (engine_paused)
    {
        /* DMA is stopped while paused, nothing to service. */
        paused_samples += ts - pause_last_ts;
        pause_last_ts = ts;
        return PLAYER_ENGINE_BUSY;
    }

    if (audio_started) audio_service(0);

    uint32_t eff = ts - paused_samples;

    if (shown_frame >= g_total_frames)
    {
        if (!audio_started) return PLAYER_ENGINE_EOF;
        return (eff >= g_adpcm_max_samples) ? PLAYER_ENGINE_EOF : PLAYER_ENGINE_BUSY;
    }

    if (audio_started && g_adpcm_max_samples > 0)
    {
        /* Video is clocked by the audio sample counter, exactly as the
         * original player. This also removes the vertical "breathing". */
        uint32_t target = (uint32_t)(((uint64_t)eff * g_total_frames) / g_adpcm_max_samples);
        if (target >= g_total_frames) target = g_total_frames - 1;
        if (shown_frame > target) return PLAYER_ENGINE_BUSY;
    }
    else
    {
        /* No audio track: fall back to raster pacing (~29 fps). */
        if (last_buf != 0 && (frame_counter - last_publish_fc) < 2u)
            return PLAYER_ENGINE_BUSY;
    }

    uint8_t (*back)[COLS] = display_acquire_back();
    if (back == 0) return PLAYER_ENGINE_BUSY;

    if (last_buf == 0) memset(back, 0, FB_H * COLS);
    else               memcpy(back, last_buf, FB_H * COLS);

    g_frame_read_error = 0;

    uint32_t t0 = DWT->CYCCNT;
    decode_frame_into(back, shown_frame);
    uint32_t us = (DWT->CYCCNT - t0) / 168u;
    if (us > diag_decode_max_us) diag_decode_max_us = us;

    if (g_frame_read_error)
    {
        snprintf(engine_error_msg, sizeof engine_error_msg, "DECODE_FAIL");
        engine_failed = 1;
        return PLAYER_ENGINE_ERROR;
    }

    display_publish(back);
    last_buf = back;
    last_publish_fc = frame_counter;
    last_shown_frame = shown_frame;
    shown_frame++;

    return PLAYER_ENGINE_OK;
}

void player_engine_close(void)
{
    if (audio_started)
    {
        Audio_Stop();
        audio_started = 0;
    }

    if (engine_open)
    {
        media_close();
        engine_open = 0;
    }

    current_file_index = -1;
    shown_frame = 0;
    last_shown_frame = 0xFFFFFFFF;
    last_buf = 0;
    last_publish_fc = 0;
    g_frame_read_error = 0;
    engine_failed = 0;
    engine_paused = 0;
    engine_error_msg[0] = '\0';
    index_cache_reset();

    total_samples = 0;
    paused_samples = 0;
    pause_last_ts = 0;
    audio_free_half = 2;
    last_filled_half = 2;
    audio_half_pending[0] = 0;
    audio_half_pending[1] = 0;
    adpcm_total = 0;
    adpcm_nib = 0;
    adpcm_idx = 0;
    adpcm_pred = 0;
    audio_cache_pos = 0;
    audio_cache_len = 0;
    video_cache_reset();
}

int player_engine_is_open(void)   { return engine_open; }
int player_engine_failed(void)    { return engine_failed; }
int player_engine_finished(void)  { return (engine_open && shown_frame >= g_total_frames) ? 1 : 0; }
const char *player_engine_error(void) { return engine_error_msg[0] ? engine_error_msg : 0; }

void player_engine_set_pause(int on)
{
    if (on && !engine_paused)
    {
        pause_last_ts = total_samples;

        /*
         * Pause stops the audio clock entirely: no I2S DMA traffic at all.
         * total_samples freezes, so the video stays on the same frame and
         * eff = total_samples - paused_samples remains constant.
         *
         * This also isolates the bus-traffic hypothesis: if the scanline
         * disappears here, I2S DMA is what disturbs the scanout.
         */
        if (audio_started)
        {
            DMA1_Stream4->CR &= ~DMA_SxCR_EN;
            while (DMA1_Stream4->CR & DMA_SxCR_EN) { IWDG->KR = 0xAAAA; }

            SPI2->I2SCFGR &= ~(1U << 10);
            SPI2->CR1 &= ~SPI_CR1_SPE;
        }
    }
    else if (!on && engine_paused)
    {
        if (audio_started)
        {
            /* Resume from the current buffer position. */
            SPI2->I2SCFGR |= (1U << 10);
            SPI2->CR1 |= SPI_CR1_SPE;
            DMA1_Stream4->CR |= DMA_SxCR_EN;
        }
    }

    engine_paused = on ? 1 : 0;
}

int player_engine_is_paused(void) { return engine_paused; }

uint32_t player_engine_get_max_frame_bytes(void) { return diag_max_frame_bytes; }
uint32_t player_engine_get_decode_max_us(void)   { return diag_decode_max_us; }
uint32_t player_engine_get_audio_overrun(void)   { return audio_overrun; }
uint32_t player_engine_get_truncated(void)       { return diag_truncated; }

uint8_t *player_engine_get_scratch(void)         { return frame_decode_buffer; }