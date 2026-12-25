/*
 * EGA Unified main.
 *
 * Canonical timing:
 *   TIM_ARR_VAL   = 3844
 *   TIM_CCR_HSYNC = 955
 *   TOTAL_LINES   = 372
 *   FB_H          = 350
 *   VISIBLE_LINES = 350
 *   VSYNC_START   = 350
 *   VSYNC_END     = 363
 *   bit-bang      = 10 NOP per bit
 *
 * Timing evidence:
 *   HSYNC period ≈ 45.771 us
 *   HSYNC low    ≈ 34.5 us
 *   VIDEO total  ≈ 30.8 us
 *   margin       ≈ +3.7 us
 *
 * Terminal kernel:
 *   term_text.c from USB_Monitor is canonical stable terminal.
 *
 * Player producer:
 *   not ported yet in this stage.
 */
#include "stm32f4xx_hal.h"
#include "usbd_core.h"
#include "usbd_desc.h"
#include "usbd_cdc.h"
#include "usbd_cdc_if.h"

#include <string.h>
#include <stdio.h>
#include "term_text.h"
#include "app_mode.h"
#include "button.h"
#include "boot_post.h"
#include "display.h"
#include "media.h"
#include "media_backends.h"
#include "player_engine.h"
#include "player_text.h"
#include "sdio_driver.h"

/* Set by CDC_Control_FS when the host opens the port at 31337 baud. */
extern volatile uint8_t usb_magic_baud_seen;
USBD_HandleTypeDef hUsbDeviceFS;
extern PCD_HandleTypeDef hpcd_USB_OTG_FS;

void SystemClock_Config(void);

void SysTick_Handler(void)
{
    HAL_IncTick();
}

void OTG_FS_IRQHandler(void)
{
    HAL_PCD_IRQHandler(&hpcd_USB_OTG_FS);
}

/*
 * Video timing identical to SD_player firmware.
 * Do not change these values during bring-up.
 */
#define PIN_VIDEO       8
#define PIN_VSYNC       7
#define PIN_HSYNC       6

#define TIM_ARR_VAL         3844
#define TIM_CCR_HSYNC       955
#define TOTAL_LINES         372
#define FB_H                350
#define VISIBLE_LINES       350
#define VSYNC_START         350
#define VSYNC_END           363
#define COLS                40
#define FRAME_BYTES         (FB_H * COLS)

/*
 * Triple buffer.
 *
 * disp_buf   - currently displayed by TIM4 IRQ.
 * pending_buf- ready to be swapped at frame end.
 * write_buf  - filled by main loop from USB packets.
 *
 * These buffers are CPU-only. No DMA touches them.
 * Therefore CCM RAM is safe here.
 */
static uint8_t frame_a[FB_H][COLS] __attribute__((section(".ccmram"), aligned(4)));
static uint8_t frame_b[FB_H][COLS] __attribute__((section(".ccmram"), aligned(4)));
static uint8_t frame_c[FB_H][COLS] __attribute__((section(".ccmram"), aligned(4)));

static volatile uint8_t (* volatile disp_buf)[COLS]
    __attribute__((section(".ccmram"), aligned(4)));static uint8_t (* write_buf)[COLS];
static volatile uint8_t (* volatile pending_buf)[COLS]
    __attribute__((section(".ccmram"), aligned(4)));

volatile uint16_t current_line
    __attribute__((section(".ccmram"), aligned(4))) = 0;
volatile uint32_t frame_counter
    __attribute__((section(".ccmram"), aligned(4))) = 0;

volatile uint32_t usb_frames_received = 0;
volatile uint32_t usb_frames_published = 0;
volatile uint32_t usb_frame_busy_drops = 0;
volatile uint32_t usb_frame_len_errors = 0;
volatile uint32_t usb_buf_alias_errors = 0;
volatile uint8_t  usb_frame_ready = 0;
/*
 * Stage 2: application mode and source menu state.
 *
 * PA1=HIGH -> APP_MODE_TERMINAL
 * PA1=LOW  -> APP_MODE_SOURCE_MENU
 *
 * USB PACKETS menu item enters APP_MODE_USB_PACKETS,
 * which behaves like the old USB_Monitor packet mode.
 *
 * SD / FLASH / PROG are placeholders for later stages.
 */
static app_mode_t app_mode = APP_MODE_SOURCE_MENU;

static int menu_selected = 0;
static char menu_status[40];
static uint8_t menu_dirty = 1;
static uint8_t terminal_init_stage = 0;

#define TERM_RX_BUDGET_PER_BLANK 4
#define MENU_ITEM_COUNT 4

static const char * const menu_items[MENU_ITEM_COUNT] =
{
    "SD CARD",
    "SPI FLASH",
    "USB PACKETS",
    "PROGRAM FLASH"
};
/*
 * Binary packet protocol.
 *
 * Header:
 *   byte 0: magic0 = 0xAA
 *   byte 1: magic1 = 0x55
 *   byte 2: type
 *   byte 3: flags
 *   byte 4: seq_l
 *   byte 5: seq_h
 *   byte 6: len_l
 *   byte 7: len_h
 *
 * Payload:
 *   len bytes
 */
#define PKT_MAGIC0          0xAAu
#define PKT_MAGIC1          0x55u
#define PKT_HDR_SIZE        8u

#define PKT_MAX_PAYLOAD     16384u

#define PKT_TYPE_PING       0x01u
#define PKT_TYPE_STRESS     0x02u
#define PKT_TYPE_FRAME_FULL 0x03u

#define PKT_TYPE_ACK        0x80u
#define PKT_TYPE_NACK       0x81u
#define PKT_TYPE_STATS      0x82u

#ifdef USB_SEND_STATS
#undef USB_SEND_STATS
#endif
#define USB_SEND_STATS 0
enum
{
    PS_WAIT_M0 = 0,
    PS_WAIT_M1,
    PS_HDR,
    PS_PAYLOAD,
    PS_SKIP_PAYLOAD
};

static uint8_t parser_state = PS_WAIT_M0;

static uint8_t  pkt_hdr[PKT_HDR_SIZE];
static uint8_t  pkt_hdr_pos;

static uint8_t  pkt_payload[PKT_MAX_PAYLOAD];
static uint32_t pkt_payload_pos;
static uint32_t pkt_payload_len;

static uint8_t  pkt_type;
static uint8_t  pkt_flags;
static uint16_t pkt_seq;

static uint32_t stat_ping;
static uint32_t stat_stress;
static uint32_t stat_frame_full;
static uint32_t stat_unknown;
static uint32_t stat_payload_bytes;

static uint32_t stat_last_tick;

/*
 * Small TX queue.
 *
 * ACK and STATS are queued and sent non-blocking.
 */
#define TXQ_SLOTS 8
#define TXQ_MAX   256

static uint8_t  tx_q_buf[TXQ_SLOTS][TXQ_MAX];
static uint16_t tx_q_len[TXQ_SLOTS];
static uint8_t  tx_q_head = 0;
static uint8_t  tx_q_tail = 0;

volatile uint32_t usb_tx_q_dropped = 0;
/* BOOT MODE PROBE (Step 1): raw PA1 bit, 0/1, meaning TBD after observing both positions.
   Mirrors SD_player main() read sequence. Does NOT affect cache/timing/video. */
volatile uint8_t g_boot_mode = 0;
static void tx_queue(const uint8_t *buf, uint16_t len)
{
    uint8_t next;

    if (len > TXQ_MAX)
    {
        usb_tx_q_dropped++;
        return;
    }

    next = (uint8_t)((tx_q_head + 1u) % TXQ_SLOTS);

    if (next == tx_q_tail)
    {
        usb_tx_q_dropped++;
        return;
    }

    memcpy(tx_q_buf[tx_q_head], buf, len);
    tx_q_len[tx_q_head] = len;
    tx_q_head = next;
}

static void tx_try(void)
{
    uint8_t res;

    if (tx_q_head == tx_q_tail)
    {
        return;
    }

    res = usb_tx_send(tx_q_buf[tx_q_tail], tx_q_len[tx_q_tail]);

    if (res == USBD_OK)
    {
        tx_q_tail = (uint8_t)((tx_q_tail + 1u) % TXQ_SLOTS);
    }
    else if (res == USBD_BUSY)
    {
        /* Host has not consumed previous IN packet yet. Retry later. */
    }
    else
    {
        usb_tx_q_dropped++;
        tx_q_tail = (uint8_t)((tx_q_tail + 1u) % TXQ_SLOTS);
    }
}

static void send_ack(uint8_t ack_for_type,
                     uint16_t seq,
                     uint8_t status,
                     uint16_t echoed_len)
{
    uint8_t buf[12];

    buf[0] = PKT_MAGIC0;
    buf[1] = PKT_MAGIC1;
    buf[2] = PKT_TYPE_ACK;
    buf[3] = 0u;
    buf[4] = (uint8_t)(seq & 0xFFu);
    buf[5] = (uint8_t)((seq >> 8) & 0xFFu);
    buf[6] = 4u;
    buf[7] = 0u;

    buf[8]  = ack_for_type;
    buf[9]  = status;
    buf[10] = (uint8_t)(echoed_len & 0xFFu);
    buf[11] = (uint8_t)((echoed_len >> 8) & 0xFFu);

    tx_queue(buf, sizeof(buf));
}

static void send_nack(uint8_t nack_for_type,
                      uint16_t seq,
                      uint8_t reason)
{
    uint8_t buf[10];

    buf[0] = PKT_MAGIC0;
    buf[1] = PKT_MAGIC1;
    buf[2] = PKT_TYPE_NACK;
    buf[3] = 0u;
    buf[4] = (uint8_t)(seq & 0xFFu);
    buf[5] = (uint8_t)((seq >> 8) & 0xFFu);
    buf[6] = 2u;
    buf[7] = 0u;

    buf[8] = nack_for_type;
    buf[9] = reason;

    tx_queue(buf, sizeof(buf));
}

#if USB_SEND_STATS
static void send_stats(void)
{
    uint8_t payload[192];
    int n;
    uint8_t pkt[8 + 192];

    n = snprintf((char *)payload,
                 sizeof(payload),
                 "RX p=%lu b=%lu ov=%lu av=%lu TX ok=%lu qdr=%lu "
                 "PKT p=%lu s=%lu f=%lu u=%lu "
                 "FR rx=%lu pub=%lu busy=%lu err=%lu alias=%lu mode=%u",
                 (unsigned long)usb_rx_packets,
                 (unsigned long)usb_rx_bytes,
                 (unsigned long)usb_rx_overruns,
                 (unsigned long)usb_rx_available(),
                 (unsigned long)usb_tx_success,
                 (unsigned long)usb_tx_q_dropped,
                 (unsigned long)stat_ping,
                 (unsigned long)stat_stress,
                 (unsigned long)stat_frame_full,
                 (unsigned long)stat_unknown,
                 (unsigned long)usb_frames_received,
                 (unsigned long)usb_frames_published,
                 (unsigned long)usb_frame_busy_drops,
                 (unsigned long)usb_frame_len_errors,
                 (unsigned long)usb_buf_alias_errors,
                 (unsigned)g_boot_mode);

    if (n < 0)
    {
        n = 0;
    }

    if (n > (int)sizeof(payload))
    {
        n = (int)sizeof(payload);
    }

    pkt[0] = PKT_MAGIC0;
    pkt[1] = PKT_MAGIC1;
    pkt[2] = PKT_TYPE_STATS;
    pkt[3] = 0u;
    pkt[4] = 0u;
    pkt[5] = 0u;
    pkt[6] = (uint8_t)(n & 0xFFu);
    pkt[7] = (uint8_t)((n >> 8) & 0xFFu);

    memcpy(&pkt[8], payload, (uint32_t)n);

    tx_queue(pkt, (uint16_t)(8 + n));
}
#endif

static void handle_packet(void)
{
    stat_payload_bytes += pkt_payload_len;

    switch (pkt_type)
    {
        case PKT_TYPE_PING:
            stat_ping++;
            send_ack(pkt_type, pkt_seq, 0u, (uint16_t)pkt_payload_len);
            break;

        case PKT_TYPE_STRESS:
            stat_stress++;
            send_ack(pkt_type, pkt_seq, 0u, (uint16_t)pkt_payload_len);
            break;

        case PKT_TYPE_FRAME_FULL:
        {
            uint8_t alias = 0u;

            stat_frame_full++;

            if (pkt_payload_len != FRAME_BYTES)
            {
                usb_frame_len_errors++;
                send_nack(pkt_type, pkt_seq, 1u);
                break;
            }

            if (usb_frame_ready)
            {
                /*
                 * Previous frame has not been published yet.
                 * Drop this one to avoid tearing / buffer corruption.
                 */
                usb_frame_busy_drops++;
                send_nack(pkt_type, pkt_seq, 2u);
                break;
            }

            /*
             * Defensive alias check.
             *
             * write_buf must never equal disp_buf or pending_buf.
             * If it does, memcpy() would corrupt the currently displayed frame
             * or the frame already queued for swap.
             *
             * Mask only TIM4, because TIM4 is the only ISR that swaps
             * disp_buf/pending_buf at frame end.
             */
            NVIC_DisableIRQ(TIM4_IRQn);

            alias = ((const void *)write_buf == (const void *)disp_buf) ||
                    ((const void *)write_buf == (const void *)pending_buf);

            if (alias)
            {
                usb_buf_alias_errors++;
            }

            NVIC_EnableIRQ(TIM4_IRQn);

            if (alias)
            {
                usb_frame_busy_drops++;
                send_nack(pkt_type, pkt_seq, 3u);
                break;
            }

            memcpy((void *)write_buf, pkt_payload, FRAME_BYTES);
            usb_frames_received++;
            usb_frame_ready = 1u;
            send_ack(pkt_type, pkt_seq, 0u, (uint16_t)pkt_payload_len);
            break;
        }

        default:
            stat_unknown++;
            send_nack(pkt_type, pkt_seq, 1u);
            break;
    }

    pkt_type = 0u;
    pkt_flags = 0u;
    pkt_seq = 0u;
    pkt_payload_len = 0u;
    pkt_payload_pos = 0u;
}

static void process_byte(uint8_t b)
{
    switch (parser_state)
    {
        case PS_WAIT_M0:
            if (b == PKT_MAGIC0)
            {
                pkt_hdr[0] = b;
                parser_state = PS_WAIT_M1;
            }
            break;

        case PS_WAIT_M1:
            if (b == PKT_MAGIC1)
            {
                pkt_hdr[1] = b;
                pkt_hdr_pos = 2u;
                parser_state = PS_HDR;
            }
            else if (b == PKT_MAGIC0)
            {
                pkt_hdr[0] = b;
            }
            else
            {
                parser_state = PS_WAIT_M0;
            }
            break;

        case PS_HDR:
            pkt_hdr[pkt_hdr_pos++] = b;

            if (pkt_hdr_pos >= PKT_HDR_SIZE)
            {
                pkt_type  = pkt_hdr[2];
                pkt_flags = pkt_hdr[3];
                pkt_seq   = (uint16_t)pkt_hdr[4] |
                            ((uint16_t)pkt_hdr[5] << 8);
                pkt_payload_len = (uint32_t)pkt_hdr[6] |
                                  ((uint32_t)pkt_hdr[7] << 8);

                if (pkt_payload_len > PKT_MAX_PAYLOAD)
                {
                    pkt_payload_pos = 0u;
                    parser_state = PS_SKIP_PAYLOAD;
                }
                else if (pkt_payload_len == 0u)
                {
                    handle_packet();
                    parser_state = PS_WAIT_M0;
                }
                else
                {
                    pkt_payload_pos = 0u;
                    parser_state = PS_PAYLOAD;
                }
            }
            break;

        case PS_PAYLOAD:
            pkt_payload[pkt_payload_pos++] = b;

            if (pkt_payload_pos >= pkt_payload_len)
            {
                handle_packet();
                parser_state = PS_WAIT_M0;
            }
            break;

        case PS_SKIP_PAYLOAD:
            pkt_payload_pos++;

            if (pkt_payload_pos >= pkt_payload_len)
            {
                parser_state = PS_WAIT_M0;
            }
            break;

        default:
            parser_state = PS_WAIT_M0;
            break;
    }
}

static void usb_process_rx(void)
{
    uint8_t b;

    while (usb_rx_read(&b, 1u) == 1u)
    {
        /* Kick inside the drain: a host that streams without pause could
           otherwise outlive the ~32 ms IWDG window and reset the board. */
        IWDG->KR = 0xAAAA;
        process_byte(b);
    }
}
static void usb_process_rx_term(void)
{
    uint8_t b;
    int processed = 0;

    /*
     * Budgeted terminal RX.
     *
     * Unbounded draining could run past the vertical blanking window and
     * mutate the active text framebuffer during visible raster.
     * The main loop wakes on every TIM4 line interrupt, so this budget is
     * applied many times per blanking interval.
     */
    while (processed < TERM_RX_BUDGET_PER_BLANK &&
           usb_rx_read(&b, 1u) == 1u)
    {
        term_in((char)b);
        processed++;
    }
}

static void terminal_redraw(void)
{
    if (!need_redraw)
    {
        return;
    }

    need_redraw = 0;

    for (int r = 0; r < rows; r++)
    {
        for (int c = 0; c < TERM_COLS; c++)
        {
            blit_cell((uint8_t)c, (uint8_t)r, 0);
        }
    }
}
/*
 * Stage 2 source menu helpers.
 *
 * The menu is drawn into term_fb, because in source-menu mode disp_buf
 * points to term_fb. This keeps the terminal kernel canonical and avoids
 * introducing a second text renderer at this stage.
 *
 * We deliberately do not use print_str() for menu lines, because put_char()
 * adds a terminal prompt after '\r'. Menu lines are written with cursor_to()
 * and put_char() without carriage returns.
 */

static void app_wait_vsync(void)
{
    while (current_line < VSYNC_START)
    {
        IWDG->KR = 0xAAAA;
    }
}

static void menu_set_status(const char *msg)
{
    if (msg == 0)
    {
        menu_status[0] = '\0';
        return;
    }

    strncpy(menu_status, msg, sizeof(menu_status) - 1u);
    menu_status[sizeof(menu_status) - 1u] = '\0';
}


static void menu_draw(void)
{
    /*
     * Render off-screen and publish, exactly like pf_draw() and mm_draw().
     * The old version drew straight into term_fb, which IS the scanout buffer
     * in menu mode: measured 3903 us of drawing, i.e. 85 lines, of which 63
     * fell in the active raster. Writing identical bytes over identical ones
     * is invisible, which is why the menu looked stable while the race was
     * real; only the moving selection marker could flicker.
     *
     * Layout preserved: the old rows 0,1,3,5+i,12,20 at cell_h 16 and offset
     * 10 map to y = 10 + row*16. Row 20 -> y 330, glyph end 346 <= FB_H 350.
     */
    uint8_t (*b)[DISPLAY_COLS] = display_acquire_back();
    if (!b) return;

    memset(b, 0, FB_H * DISPLAY_COLS);

    player_draw_text(b, "EGA UNIFIED", 10, 10, 0);
    player_draw_text(b, "SELECT SOURCE", 10, 26, 0);
    player_draw_text(b, "S NEXT  D/L SELECT", 10, 58, 0);

    for (int i = 0; i < MENU_ITEM_COUNT; i++)
    {
        char line[48];

        snprintf(line, sizeof line, "%c %-12s %s",
                 (i == menu_selected) ? '>' : ' ',
                 menu_items[i], "[OK]");

        player_draw_text(b, line, 10, 90 + i * 16, 0);
    }

    if (menu_status[0] != '\0')
    {
        player_draw_text(b, menu_status, 10, 202, 0);
    }

    player_draw_text(b, "PA1 HIGH=TERM RESET TO SWITCH", 10, 330, 0);

    display_publish(b);

    need_redraw = 0;
}
/*
 * Enter a media player mode (SD or SPI Flash).
 *
 * The media stack is initialised lazily on first use and retried while no
 * source is present. If nothing is found we stay in the menu with a status;
 * both sources remain selectable, so Flash fallback always works.
 *
 * No drawing here: the engine publishes its first frame through the normal
 * blanking handoff, and until then term_fb (the menu) stays on screen.
 */
/*
 * Enter SD or Flash player mode.
 *
 * Initialises the media source (lazy, once), scans files, then hands over
 * to the player engine. If scanning finds no files we stay in the menu and
 * report it; the other source remains selectable (Flash fallback for SD).
 */
static void menu_enter_player(app_mode_t mode)
{
    static uint8_t media_inited = 0;

    /* Lazy one-shot media init. Retry if previous attempt left MEDIA_NONE. */
    if (!media_inited || media_get_source() == MEDIA_NONE)
    {
        media_init();
        media_inited = 1;
    }

    /* Prefer the requested source; if it is not available, fall back. */
    media_source_t want = (mode == APP_MODE_SD_PLAYER) ? MEDIA_SD : MEDIA_FLASH;
    if (media_get_source() != want)
    {
        if (want == MEDIA_SD)
        {
            media_force_sd_reinit();
        }
        else
        {
            media_switch_to_flash();
        }
    }

    /* Scan files into a local list to get a valid file_index. */
    static media_file_t menu_files[MEDIA_MAX_FILES];
    int count = media_scan(menu_files, MEDIA_MAX_FILES);

    if (count <= 0)
    {
        menu_set_status("NO FILES");
        menu_dirty = 1;
        return;
    }

    /* Switch into the player mode; the main loop will call
     * player_engine_open(source, 0) on first entry. */
    app_mode = mode;
    pending_buf = 0;
    usb_frame_ready = 0;
}
static void menu_enter_usb_packets(void)
{
    app_wait_vsync();

    /*
     * Switch display source from term_fb to frame_a.
     * frame_a was zeroed at boot, but clear it again to avoid showing
     * an old packet frame after returning from USB mode.
     */
    memset(frame_a, 0, sizeof(frame_a));

    disp_buf = (volatile uint8_t (*)[COLS])frame_a;
    write_buf = frame_b;
    pending_buf = 0;

    usb_frame_ready = 0;

    /*
     * Reset binary packet parser state.
     */
    parser_state = PS_WAIT_M0;
    pkt_hdr_pos = 0;
    pkt_payload_pos = 0;
    pkt_payload_len = 0;

    app_mode = APP_MODE_USB_PACKETS;

    /*
     * The user may have activated this item with a long press.
     * Reset button state so packet mode does not immediately see
     * the same long press and return to menu.
     */
    button_reset_state();
}

static void menu_return_to_source(void)
{
    app_wait_vsync();

    disp_buf = (volatile uint8_t (*)[COLS])term_fb;
    pending_buf = 0;

    usb_frame_ready = 0;

    parser_state = PS_WAIT_M0;
    pkt_hdr_pos = 0;
    pkt_payload_pos = 0;
    pkt_payload_len = 0;

    app_mode = APP_MODE_SOURCE_MENU;

    menu_set_status("");
    menu_draw();

    button_reset_state();
}

static void menu_handle_button(void)
{
    button_event_t ev = button_poll();

    if (ev == BTN_EVENT_SINGLE)
    {
        menu_selected++;

        if (menu_selected >= MENU_ITEM_COUNT)
        {
            menu_selected = 0;
        }

        menu_set_status("");
        menu_dirty = 1;
    }
    else if (ev == BTN_EVENT_DOUBLE || ev == BTN_EVENT_LONG)
    {
        if (menu_selected == 2)
        {
            menu_enter_usb_packets();
        }
        else if (menu_selected == 0 || menu_selected == 1)
        {
            menu_enter_player((menu_selected == 0) ? APP_MODE_SD_PLAYER
                                                    : APP_MODE_FLASH_PLAYER);
        }
        else if (menu_selected == 3)
        {
            app_mode = APP_MODE_PROG_FLASH;
        }
        else
        {
            menu_set_status("NOT PORTED YET");
            menu_dirty = 1;
        }
    }
}

static void packet_handle_button(void)
{
    button_event_t ev = button_poll();

    /*
     * Long press returns from USB packet mode to source menu.
     * Short/single presses are ignored in packet mode for now.
     */
    if (ev == BTN_EVENT_LONG)
    {
        menu_return_to_source();
    }
}

/*
 * Stage 3d: static POST.
 *
 * Draw full POST off-screen into frame_b while term_fb is displayed.
 * Then publish frame_b at vertical blank, hold it briefly, and return
 * to term_fb for the source menu.
 *
 * This is intentionally not animated yet. It is a safety-first integration
 * of boot_post.c and player_text.c.
 */

/*
 * Static POST presentation.
 *
 * The POST frame is pre-rendered into frame_c BEFORE enable_video(),
 * so no text rendering happens while TIM4 is scanning out.
 *
 * This function only publishes the prepared frame during vertical blank,
 * holds it for a fixed number of frames, then returns to the text buffer.
 *
 * Hold uses frame_counter, NOT app_wait_vsync(): app_wait_vsync() only
 * waits for entry into blanking and returns immediately if already there,
 * so a loop of it is not a frame delay.
 *
 * __WFI() keeps the CPU asleep between interrupts, which measurably
 * reduces scanout disturbance compared to a busy spin.
 */
static void show_static_post_then_menu(void)
{
    app_wait_vsync();
    disp_buf = (volatile uint8_t (*)[COLS])frame_c;
    pending_buf = 0;

    uint32_t start_frame = frame_counter;

    while ((frame_counter - start_frame) < 120u)
    {
        __WFI();
        IWDG->KR = 0xAAAA;
    }

    app_wait_vsync();
    disp_buf = (volatile uint8_t (*)[COLS])term_fb;
    pending_buf = 0;

    /*
     * Do not draw the menu here. Let the main loop redraw it inside
     * vertical blanking.
     */
    menu_dirty = 1;
}

static void choose_write_buf(void)
{
    void *d = (void *)disp_buf;
    void *p = (void *)pending_buf;

    if ((void *)frame_a != d && (void *)frame_a != p)
    {
        write_buf = frame_a;
    }
    else if ((void *)frame_b != d && (void *)frame_b != p)
    {
        write_buf = frame_b;
    }
    else
    {
        write_buf = frame_c;
    }
}

static uint8_t try_publish_frame(void)
{
    uint8_t published = 0u;

    /*
     * Fast path without interrupt masking.
     *
     * In idle/no-frame state usb_frame_ready is usually 0, so we must NOT
     * disable IRQs on every main-loop iteration.
     */
    if (usb_frame_ready == 0u)
    {
        return 0u;
    }

    if (current_line < VSYNC_START)
    {
        return 0u;
    }

    if (pending_buf != 0)
    {
        return 0u;
    }

    /*
     * Only the actual handoff needs protection against TIM4 frame-end swap.
     * Disable only TIM4, not all interrupts.
     */
    NVIC_DisableIRQ(TIM4_IRQn);

    /*
     * Recheck under mask: state may have changed between unlocked checks
     * and entering the critical section.
     */
    if (usb_frame_ready != 0u &&
        current_line >= VSYNC_START &&
        pending_buf == 0)
    {
        pending_buf = write_buf;
        usb_frames_published++;
        usb_frame_ready = 0u;

        choose_write_buf();

        published = 1u;
    }

    NVIC_EnableIRQ(TIM4_IRQn);

    return published;
}
/*
 * Generic display publish API. See display.h for the producer contract.
 *
 * This is a thin wrapper over the already proven USB packet path:
 * write_buf is maintained by choose_write_buf() and never aliases the
 * scanout or pending buffer, and try_publish_frame() performs the handoff
 * only during vertical blank under a TIM4 mask.
 *
 * usb_frame_ready is the generic "a frame is ready" flag; the name is
 * historical. Only one producer is active at a time because the active
 * producer is selected by app_mode.
 */
uint8_t (*display_acquire_back(void))[COLS]
{
    return write_buf;
}

void display_publish(uint8_t (*buf)[COLS])
{
    if (buf == 0)
    {
        return;
    }

    /*
     * Refuse to publish the live scanout buffer or a frame already queued.
     * Checked under TIM4 mask because the ISR swaps disp/pending at frame end.
     */
    NVIC_DisableIRQ(TIM4_IRQn);

    if ((const void *)buf != (const void *)disp_buf &&
        (const void *)buf != (const void *)pending_buf)
    {
        write_buf = buf;
        usb_frame_ready = 1u;
    }

    NVIC_EnableIRQ(TIM4_IRQn);
}
const uint8_t (*display_get_front(void))[COLS]
{
    /*
     * A single 32-bit load of the pointer is atomic on Cortex-M4, so no TIM4
     * mask is needed. Adding one would delay interrupt entry, which is the
     * M2-class mechanism we measured, and this runs once per frame.
     *
     * volatile is dropped deliberately: the contract is read-only seeding
     * for delta decode. Writing through the returned pointer is forbidden,
     * the front buffer belongs to the scanner.
     */
    return (const uint8_t (*)[COLS])disp_buf;
}
static void enable_video(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM4EN;

    GPIOB->MODER = (GPIOB->MODER & ~((3U << (PIN_HSYNC * 2)) | (3U << (PIN_VSYNC * 2)))) |
                   ((2U << (PIN_HSYNC * 2)) | (1U << (PIN_VSYNC * 2)));

    GPIOB->AFR[0] = (GPIOB->AFR[0] & ~(0xFU << (PIN_HSYNC * 4))) |
                    (2U << (PIN_HSYNC * 4));

    GPIOB->BSRR = (1U << PIN_VSYNC);

    GPIOB->MODER = (GPIOB->MODER & ~(3U << (PIN_VIDEO * 2))) |
                   (1U << (PIN_VIDEO * 2));

    GPIOB->BSRR = (1U << (PIN_VIDEO + 16));

    TIM4->PSC = 0;
    TIM4->ARR = TIM_ARR_VAL;
    TIM4->CCR1 = TIM_CCR_HSYNC;
    TIM4->CCMR1 = (6U << 4) | (1U << 3);
    TIM4->CCER = 1;
    TIM4->DIER = 2;
    TIM4->CR1 = 1;

    NVIC_SetPriority(TIM4_IRQn, 0);
    NVIC->ISER[0] |= (1U << 30);

    __asm__ volatile ("cpsie i");
}


void TIM4_IRQHandler(void)
{
    TIM4->SR &= ~2U;

    if (current_line >= VSYNC_START && current_line < VSYNC_END)
    {
        GPIOB->BSRR = (1U << (PIN_VSYNC + 16));
    }
    else
    {
        GPIOB->BSRR = (1U << PIN_VSYNC);
    }

    if (current_line < VISIBLE_LINES)
    {
        uint32_t vo = (1U << (PIN_VIDEO + 16));
        uint32_t vn = (1U << PIN_VIDEO);

        /*
         * IMPORTANT:
         * row MUST be volatile.
         * This prevents the compiler from changing bit-bang timing.
         */
        volatile uint8_t *row = disp_buf[current_line];

        for (int b = 0; b < 40; b++)
        {
            uint8_t p = row[b];

            GPIOB->BSRR = (p & 0x80) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x40) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x20) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x10) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x08) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x04) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x02) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop");
            GPIOB->BSRR = (p & 0x01) ? vn : vo; __asm volatile("nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop");
        }

        GPIOB->BSRR = vo;
    }
    else
    {
        GPIOB->BSRR = (1U << (PIN_VIDEO + 16));
    }

    current_line++;

    if (current_line >= TOTAL_LINES)
    {
        current_line = 0;
        frame_counter++;

        if (pending_buf)
        {
            disp_buf = pending_buf;
            pending_buf = 0;
        }
    }
}
/* ============================================================================
 * MEDIA SESSION — file menu + playback, ported from SD_player.c
 *
 * One session = one source. SD session lists only SD files, Flash session
 * only Flash files plus RECHECK SD CARD. No mixed list, no source guessing.
 *
 * Source switching uses the explicit API only. media_init() is idempotent
 * and must never be used to switch backends.
 * ============================================================================
 */

#define MM_MAX_VISIBLE 17
#define MM_LEFT        10
#define MM_HEADER_Y    10
#define MM_HELP_Y      26
#define MM_LIST_Y      42
#define MM_LINE_H      16

static media_file_t mm_files[MEDIA_MAX_FILES];
static int mm_count = 0;
static int mm_sel = 0;
static int mm_win = 0;
static const char *mm_message = 0;

static int media_select_source(media_source_t want)
{
    if (want == MEDIA_SD)
    {
        if (media_get_source() == MEDIA_SD) return 1;
        return (media_force_sd_reinit() == MEDIA_SD) ? 1 : 0;
    }

    if (media_get_source() != MEDIA_FLASH) media_switch_to_flash();
    return (media_get_source() == MEDIA_FLASH) ? 1 : 0;
}

static int mm_total(void)
{
    return mm_count + 1 + ((media_get_source() == MEDIA_FLASH) ? 1 : 0);
}


static void mm_draw(void)
{
    uint8_t (*b)[DISPLAY_COLS] = display_acquire_back();
    if (!b) return;

    memset(b, 0, FB_H * DISPLAY_COLS);

    {
        char hdr[48];
        snprintf(hdr, sizeof hdr, "%s D%lu/%lu",
                 (media_get_source() == MEDIA_SD) ? "SD" : "FLASH",
                 (unsigned long)SD_GetDmaOkCount(),
                 (unsigned long)SD_GetDmaFailCount());
        player_draw_text(b, hdr, MM_LEFT, MM_HEADER_Y, 0);
    }
    player_draw_text(b, "S NEXT  D/L PLAY  HOLD STOP", MM_LEFT, MM_HELP_Y, 0);

    int total = mm_total();

    for (int i = 0; i < MM_MAX_VISIBLE; i++)
    {
        int idx = mm_win + i;
        if (idx >= total) break;

        char line[48];
        char mark = (idx == mm_sel) ? '>' : ' ';

        if (idx < mm_count)
        {
            char sz[12];
            uint32_t s = mm_files[idx].size;
            if (s == 0)                 snprintf(sz, sizeof sz, "FLASH");
            else if (s >= 1024u*1024u)  snprintf(sz, sizeof sz, "%luMB", (unsigned long)(s/(1024u*1024u)));
            else if (s >= 1024u)        snprintf(sz, sizeof sz, "%luKB", (unsigned long)(s/1024u));
            else                        snprintf(sz, sizeof sz, "%luB",  (unsigned long)s);

            snprintf(line, sizeof line, "%c%2d %.16s %s", mark, idx + 1, mm_files[idx].name, sz);
        }
        else if (idx == mm_count)
        {
            snprintf(line, sizeof line, "%c   < BACK TO SOURCE", mark);
        }
        else
        {
            snprintf(line, sizeof line, "%c   RECHECK SD CARD", mark);
        }

        player_draw_text(b, line, MM_LEFT, MM_LIST_Y + i * MM_LINE_H, 0);
    }

    /* 17 list rows end at 313. Message at 314, diagnostics at 330. */
    if (mm_message)
    {
        player_draw_text(b, mm_message, MM_LEFT, 314, 0);
    }

    {
        char dg[48];
        snprintf(dg, sizeof dg, "M%lu T%lu O%lu X%lu",
                 (unsigned long)player_engine_get_max_frame_bytes(),
                 (unsigned long)player_engine_get_decode_max_us(),
                 (unsigned long)player_engine_get_audio_overrun(),
                 (unsigned long)player_engine_get_truncated());
        player_draw_text(b, dg, MM_LEFT, 330, 0);
    }


    display_publish(b);
}

static void mm_move(int dir)
{
    int total = mm_total();
    if (total < 1) total = 1;

    mm_sel += dir;
    if (mm_sel < 0)      mm_sel = total - 1;
    if (mm_sel >= total) mm_sel = 0;

    if (mm_sel < mm_win) mm_win = mm_sel;
    if (mm_sel >= mm_win + MM_MAX_VISIBLE) mm_win = mm_sel - MM_MAX_VISIBLE + 1;
    if (mm_win < 0) mm_win = 0;
}

static int mm_wait_selection(void)
{
    for (;;)
    {
        IWDG->KR = 0xAAAA;

        /* mm_draw only queues; the handoff happens here, not in a spin. */
        try_publish_frame();

        button_event_t ev = button_poll();
        if (ev == BTN_EVENT_SINGLE)
        {
            mm_move(1);
            mm_draw();
        }
        else if (ev == BTN_EVENT_DOUBLE || ev == BTN_EVENT_LONG)
        {
            return mm_sel;
        }

        /* Same reasoning as mm_play: spin, do not sleep. */
    }
}

/* Returns: 1 = user stopped, 0 = finished, -1 = error. */
static int mm_play(int index)
{
    button_reset_state();

    if (player_engine_open(media_get_source(), index, mm_files[index].size) != PLAYER_ENGINE_OK)
    {
        return -1;
    }

    int result = 1;

    for (;;)
    {
        IWDG->KR = 0xAAAA;

        button_play_event_t pe = button_poll_playback();
        if (pe == BTN_PLAY_LONG) { result = 1; break; }
        if (pe == BTN_PLAY_SHORT)
        {
            player_engine_set_pause(!player_engine_is_paused());
        }

        int svc = player_engine_service();
        if (svc == PLAYER_ENGINE_ERROR) { result = -1; break; }
        if (svc == PLAYER_ENGINE_EOF)   { result = 0;  break; }

        try_publish_frame();

        /*
         * No WFI here on purpose.
         *
         * The original SD_player spun continuously in play_file() and had
         * zero image jitter. With WFI the core alternates between sleeping
         * and awake, and wake-up adds a variable number of cycles to TIM4
         * entry -> the line start shifts horizontally. Busy-spinning keeps
         * interrupt entry deterministic.
         */
    }

    player_engine_close();
    button_reset_state();
    return result;
}

static void media_session_run(media_source_t want)
{
    mm_message = 0;

    if (!media_select_source(want))
    {
        mm_count = 0;
        mm_message = "SOURCE UNAVAILABLE";
    }
    else
    {
        mm_count = media_scan(mm_files, MEDIA_MAX_FILES);
        if (mm_count <= 0) { mm_count = 0; mm_message = "NO FILES"; }
    }

    mm_sel = 0;
    mm_win = 0;
    button_reset_state();

    for (;;)
    {
        mm_draw();
        int sel = mm_wait_selection();

        if (sel == mm_count) return;                 /* BACK TO SOURCE */

        if (sel == mm_count + 1)                     /* RECHECK SD CARD */
        {
            if (media_force_sd_reinit() == MEDIA_SD)
            {
                mm_count = media_scan(mm_files, MEDIA_MAX_FILES);
                mm_sel = 0; mm_win = 0;
                mm_message = "SD READY";
            }
            else
            {
                mm_message = "NO SD CARD";
            }
            continue;
        }

        mm_message = 0;
        int r = mm_play(sel);

        if (r < 0)
        {
            if (media_get_source() == MEDIA_SD)
            {
                media_switch_to_flash();
                mm_count = media_scan(mm_files, MEDIA_MAX_FILES);
                if (mm_count < 0) mm_count = 0;
                mm_sel = 0; mm_win = 0;
                mm_message = "SD ERROR - FLASH";
            }
            else
            {
                mm_message = "FLASH ERROR";
            }
        }
        else if (r == 0)
        {
            mm_message = "FINISHED";
        }
    }
}
/* ============================================================================
 * PROG FLASH — SPI Flash writer over USB CDC
 *
 * Byte-compatible with the legacy UART flasher protocol, so the existing
 * host tooling keeps working:
 *   'I'      -> 3 bytes JEDEC ID
 *   'C'      -> 'O' then 'D'   (reset address; no dialup sound, no beeper)
 *   'W'+256B -> erase sector on 4K boundary, program page, 'K'
 *   'R'      -> 256 bytes, address += 256
 *   'P'      -> 'O', accept wash/stats, patch sector 0, 'K'
 *
 * Runs over the same CDC port as the terminal. No separate flasher firmware,
 * no SWD steps, no external USB-serial adapter.
 * ============================================================================
 */
/* 0 = writing, 1 = reading. Shown on the service screen. */
static uint8_t pf_read_mode = 0;

/* Transfer size announced by the host via 'S'. 0 = unknown, fall back to chip. */
static uint32_t pf_expected = 0;
static uint32_t pf_capacity(uint32_t id)
{
    switch (id & 0xFFu)
    {
        case 0x15: return 2u * 1024u * 1024u;
        case 0x16: return 4u * 1024u * 1024u;
        case 0x17: return 8u * 1024u * 1024u;
        case 0x18: return 16u * 1024u * 1024u;
        default:   return 8u * 1024u * 1024u;
    }
}

/* Queue bytes, waiting for a free slot. */
static void pf_send(const uint8_t *p, uint16_t len)
{
    while (((uint8_t)((tx_q_head + 1u) % TXQ_SLOTS)) == tx_q_tail)
    {
        IWDG->KR = 0xAAAA;
        tx_try();
    }

    tx_queue(p, len);
    tx_try();
}

/* Bounded single-byte receive. Returns 0 on host timeout. */
static int pf_rx(uint8_t *b)
{
    uint32_t guard = 0;

    while (usb_rx_read(b, 1u) != 1u)
    {
        IWDG->KR = 0xAAAA;
        tx_try();

        if (++guard > 3000000u) return 0;
    }

    return 1;
}

static void pf_draw(uint32_t addr, uint32_t written, uint32_t errors, uint32_t cap)
{
    uint8_t (*b)[DISPLAY_COLS] = display_acquire_back();
    if (!b) return;

    memset(b, 0, FB_H * DISPLAY_COLS);

    player_draw_text(b, "PROGRAM FLASH", 10, 10, 0);
    player_draw_text(b, "HOLD BUTTON TO EXIT", 10, 26, 0);
    player_draw_text(b, pf_read_mode ? "MODE READ" : "MODE WRITE", 10, 42, 0);

    char line[48];

    snprintf(line, sizeof line, "ADDR %lu", (unsigned long)addr);
    player_draw_text(b, line, 10, 60, 0);

    snprintf(line, sizeof line, "WRITTEN %lu KB", (unsigned long)(written / 1024u));
    player_draw_text(b, line, 10, 80, 0);

    snprintf(line, sizeof line, "ERRORS %lu", (unsigned long)errors);
    player_draw_text(b, line, 10, 100, 0);

    /* Prefer the announced file size; chip capacity is only a fallback. */
    uint32_t denom = pf_expected ? pf_expected : cap;

    uint32_t pct = denom ? (uint32_t)(((uint64_t)addr * 100u) / denom) : 0u;
    if (pct > 100u) pct = 100u;

    snprintf(line, sizeof line, "PCT %lu", (unsigned long)pct);
    player_draw_text(b, line, 10, 130, 0);

    /* Progress bar: '+' filled, '.' empty. Both exist in the player font. */
    char bar[33];
    uint32_t filled = denom ? (uint32_t)(((uint64_t)addr * 32u) / denom) : 0u;
    if (filled > 32u) filled = 32u;

    for (uint32_t i = 0; i < 32u; i++)
    {
        bar[i] = (i < filled) ? '+' : '.';
    }
    bar[32] = '\0';

    player_draw_text(b, bar, 10, 160, 0);

    display_publish(b);
}

static void prog_flash_run(void)
{
    uint32_t addr = 0;
    uint32_t written = 0;
    uint32_t errors = 0;
    uint8_t  dirty = 1;
    int      abort = 0;
    uint8_t  b;

    /* The scratch buffer is only free while the player is closed. */
    player_engine_close();

    media_switch_to_flash();

    if (media_get_source() != MEDIA_FLASH)
    {
        pf_draw(0, 0, 1, 0);

        button_reset_state();
        while (button_poll() != BTN_EVENT_LONG) { IWDG->KR = 0xAAAA; tx_try(); }
        return;
    }

    uint32_t cap = pf_capacity(media_flash_jedec_id());
    pf_expected = 0;

    /* Drop anything the host sent before we were ready. */
    while (usb_rx_read(&b, 1u) == 1u) { }

    button_reset_state();

    for (;;)
    {
        IWDG->KR = 0xAAAA;

        if (button_poll() == BTN_EVENT_LONG) break;

        tx_try();

        /* Rendering is off-screen, so it needs no blanking gate; only the
           handoff does, and try_publish_frame checks that itself. No mm_flush:
           it spun on IWDG->KR (APB1) for up to a whole frame, which delayed
           TIM4 entry and shifted lines. Same fix as the source menu. */
        if (dirty)
        {
            pf_draw(addr, written, errors, cap);
            dirty = 0;
        }

        try_publish_frame();

        uint8_t cmd;
        if (usb_rx_read(&cmd, 1u) != 1u) continue;

        if (cmd == 'I')
        {
            uint32_t id = media_flash_jedec_id();
            uint8_t r[3];
            r[0] = (uint8_t)((id >> 16) & 0xFFu);
            r[1] = (uint8_t)((id >> 8) & 0xFFu);
            r[2] = (uint8_t)(id & 0xFFu);
            pf_send(r, 3);
        }
        else if (cmd == 'C')
        {
            addr = 0;
            written = 0;
            errors = 0;

            uint8_t ok = 'O';
            pf_send(&ok, 1);

            /* No beeper on this board: reply 'D' immediately. */
            uint8_t d = 'D';
            pf_send(&d, 1);

            dirty = 1;
        }
        else if (cmd == 'W')
        {
            uint8_t page[256];

            for (uint16_t i = 0; i < 256u; i++)
            {
                if (!pf_rx(&page[i])) { abort = 1; break; }
            }
            if (abort) break;

            uint8_t failed = 0;

            if ((addr % 4096u) == 0u)
            {
                if (media_flash_erase_sector(addr) != 0) { errors++; failed = 1; }
            }

            if (media_flash_write_page(addr, page, 256u) != 0) { errors++; failed = 1; }

            addr += 256u;
            written += 256u;
            pf_read_mode = 0;

            /* 'E' instead of 'K' aborts the host immediately instead of
             * letting it write into a sector that was never erased. */
            uint8_t ack = failed ? 'E' : 'K';
            pf_send(&ack, 1);

            /* Redraw every 64 KB: keeps the service screen cheap. Also redraw
               once the announced size is reached: the last page is usually
               partial, so it never lands on a 64 KB boundary and the bar
               would stay at 99%. */
            if ((written & 0xFFFFu) == 0u ||
                (pf_expected != 0u && written >= pf_expected)) dirty = 1;
        }
                else if (cmd == 'S')
        {
            /* Host announces the transfer size so the bar shows file progress. */
            uint8_t sz[4];
            for (int i = 0; i < 4; i++)
            {
                if (!pf_rx(&sz[i])) { abort = 1; break; }
            }
            if (abort) break;

            pf_expected = (uint32_t)sz[0]
                        | ((uint32_t)sz[1] << 8)
                        | ((uint32_t)sz[2] << 16)
                        | ((uint32_t)sz[3] << 24);
            dirty = 1;
        }
                else if (cmd == 'U')
        {
            pf_send(media_flash_get_erase_dbg(), 8);
        }
                else if (cmd == 'T')
        {
            /* Self-test on a sector far beyond any video data. */
            const uint32_t ta = 0xF00000u;
            uint8_t r[8];

            r[0] = media_flash_read_status();

            media_flash_wren_raw();
            r[1] = media_flash_read_status();

            media_flash_erase_raw(ta);
            r[2] = media_flash_read_status();

            (void)media_flash_wait_ready_public();
            r[3] = media_flash_read_status();

            if (media_flash_read_raw(ta, &r[4], 4) < 0)
            {
                r[4] = r[5] = r[6] = r[7] = 0;
            }

            pf_send(r, 8);
            dirty = 1;
        }
        else if (cmd == 'R')
        {
            uint8_t tmp[256];

            if (media_flash_read_raw(addr, tmp, 256u) < 0)
            {
                errors++;
                memset(tmp, 0, sizeof tmp);
            }

            pf_send(tmp, 256);
            addr += 256u;
            pf_read_mode = 1;

            /* Redraw every 64 KB, same cadence as writing, plus one final
               redraw at the announced end so the bar reaches 100%. */
            if ((addr & 0xFFFFu) == 0u ||
                (pf_expected != 0u && addr >= pf_expected)) dirty = 1;
        }
        else if (cmd == 'P')
        {
            uint8_t ok = 'O';
            pf_send(&ok, 1);

            uint8_t ws[2];
            if (!pf_rx(&ws[0]) || !pf_rx(&ws[1])) { abort = 1; break; }

            uint8_t *sec = player_engine_get_scratch();

            if (media_flash_read_raw(0, sec, 4096u) < 0) errors++;

            /* Header bytes 28/29 only. q_flags at 30 must stay untouched. */
            sec[28] = ws[0];
            sec[29] = ws[1];

            if (media_flash_erase_sector(0) != 0) errors++;

            for (uint32_t p = 0; p < 16u; p++)
            {
                if (media_flash_write_page(p * 256u, sec + p * 256u, 256u) != 0) errors++;
            }

            uint8_t k = 'K';
            pf_send(&k, 1);

            dirty = 1;
        }
        else
        {
            /* Unknown command: ignore, keep the stream in sync. */
        }
    }

    /* Leave the queue drained so the menu is not preceded by stale bytes. */
    for (uint32_t i = 0; i < 100000u; i++)
    {
        tx_try();
        if (tx_q_head == tx_q_tail) break;
    }

    /*
     * Discard any entry request that arrived DURING this session.
     * Every host operation opens the port at 31337, which re-arms the flag.
     * Without this clear, leaving to the menu would immediately bounce back
     * into PROGRAM FLASH and the user could never get out.
     */
    usb_magic_baud_seen = 0;
}

int main(void)
{
    IWDG->KR = 0x5555;
    IWDG->PR = 6;
    IWDG->RLR = 0xFFF;
    IWDG->KR = 0xAAAA;
    /* Step 1 probe: identical to SD_player main() pre-clock sequence.
       GPIOA clock on -> PA1 input + pull-up -> debounce -> read IDR.
       Runs on HSI (pre-PLL), same as SD_player, so the 10000-loop debounce is the proven one. */
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER &= ~(3U << (1U * 2));                                  /* PA1 = input  */
    GPIOA->PUPDR  = (GPIOA->PUPDR & ~(3U << (1U * 2))) | (1U << (1U * 2)); /* PA1 pull-up */
    for (volatile int i = 0; i < 10000; i++) { }                        /* debounce     */
    g_boot_mode = (GPIOA->IDR & (1U << 1)) ? 1U : 0U;                   /* raw bit      */
    HAL_Init();
    SystemClock_Config();

    memset(frame_a, 0, sizeof(frame_a));
    memset(frame_b, 0, sizeof(frame_b));
    memset(frame_c, 0, sizeof(frame_c));
    memset(term_fb, 0, sizeof(term_fb));

    write_buf = frame_b;
    pending_buf = 0;

    if (g_boot_mode == 0U)
    {
        app_mode = APP_MODE_SOURCE_MENU;
        disp_buf = (volatile uint8_t (*)[COLS])term_fb;

        /*
         * Pre-render POST off-screen before scanout starts.
         * frame_c is free at boot; frame_b is the USB packet write buffer.
         */
        boot_post_run(frame_c);
    }
    else
    {
        app_mode = APP_MODE_TERMINAL;
        disp_buf = (volatile uint8_t (*)[COLS])term_fb;
    }

    enable_video();

    USBD_Init(&hUsbDeviceFS, &FS_Desc, 0);
    USBD_RegisterClass(&hUsbDeviceFS, &USBD_CDC);
    USBD_CDC_RegisterInterface(&hUsbDeviceFS, &USBD_Interface_fops_FS);
    USBD_Start(&hUsbDeviceFS);

    HAL_Delay(100);

    stat_last_tick = HAL_GetTick();

#if USB_SEND_STATS
    if (app_mode == APP_MODE_USB_PACKETS)
    {
        send_stats();
    }
#endif

    /*
     * Terminal initialization is staged inside the main loop so that every
     * step runs within vertical blanking. Do not draw here.
     */
    if (app_mode == APP_MODE_SOURCE_MENU)
    {
        button_init();
        button_reset_state();
        show_static_post_then_menu();
    }

    while (1)
    {
        IWDG->KR = 0xAAAA;

        switch (app_mode)
        {
                        case APP_MODE_TERMINAL:
            {
                if (current_line >= VSYNC_START)
                {
                    if (terminal_init_stage == 0)
                    {
                        uint8_t discard;

                        /* Drop stale bytes received before the screen was ready. */
                        while (usb_rx_read(&discard, 1u) == 1u)
                        {
                        }

                        clear_screen();
                        terminal_init_stage = 1;
                    }
                    else if (terminal_init_stage == 1)
                    {
                        print_str("USB TERMINAL T2\r\n> ");
                        terminal_init_stage = 2;
                    }
                    else if (terminal_init_stage == 2)
                    {
                        redraw_all();
                        terminal_init_stage = 3;
                    }
                    else if (terminal_init_stage == 3)
                    {
                        terminal_redraw();
                        terminal_init_stage = 4;
                    }
                    else
                    {
                        usb_process_rx_term();
                        terminal_redraw();
                    }
                }
                break;
            }

                        case APP_MODE_SOURCE_MENU:
            {
                /*
                 * Host asked for PROGRAM FLASH by opening the port at 31337.
                 * Consumed ONLY here, so terminal / USB packets / player are
                 * never disturbed. If the request arrives while another mode
                 * is active it stays armed and fires on return to the menu.
                 */
                if (usb_magic_baud_seen)
                {
                    usb_magic_baud_seen = 0;
                    app_mode = APP_MODE_PROG_FLASH;
                    break;
                }

                menu_handle_button();

                /*
                 * Rendering is off-screen now, so it no longer has to wait for
                 * blanking; only the handoff does, and try_publish_frame()
                 * checks that itself. The old code drew straight into term_fb
                 * and therefore needed the gate.
                 *
                 * No mm_flush() here: it spins on IWDG->KR, which is APB1, and
                 * that write storm delays TIM4 entry and shifts the whole frame.
                 * display.h contract point 4: the main loop does the handoff.
                 */
                if (menu_dirty)
                {
                    menu_draw();
                    menu_dirty = 0;
                }

                try_publish_frame();

                break;
            }

            case APP_MODE_USB_PACKETS:
            {
                usb_process_rx();
    		try_publish_frame();
    		packet_handle_button();  /* long press returns to menu */

    		/* If the button handler sent us back to the menu, release the file. */
    		if (app_mode == APP_MODE_SOURCE_MENU)
    		{
        		player_engine_close();
    		}
    		break;
            }
case APP_MODE_SD_PLAYER:
case APP_MODE_FLASH_PLAYER:
{
    media_session_run((app_mode == APP_MODE_SD_PLAYER) ? MEDIA_SD : MEDIA_FLASH);

    app_mode = APP_MODE_SOURCE_MENU;
    app_wait_vsync();
    disp_buf = (volatile uint8_t (*)[COLS])term_fb;
    pending_buf = 0;
    usb_frame_ready = 0;
    menu_set_status("");
    menu_dirty = 1;
    break;
}
            case APP_MODE_PROG_FLASH:
            {
                prog_flash_run();

                app_mode = APP_MODE_SOURCE_MENU;
                app_wait_vsync();
                disp_buf = (volatile uint8_t (*)[COLS])term_fb;
                pending_buf = 0;
                usb_frame_ready = 0;
                menu_set_status("");
                menu_dirty = 1;
                break;
            }

            default:
            {
                app_mode = APP_MODE_SOURCE_MENU;
                break;
            }
        }

        tx_try();

#if USB_SEND_STATS
        if (app_mode == APP_MODE_USB_PACKETS &&
            (HAL_GetTick() - stat_last_tick) >= 1000u)
        {
            stat_last_tick = HAL_GetTick();

            if (((uint8_t)((tx_q_head + 1u) % TXQ_SLOTS)) != tx_q_tail)
            {
                send_stats();
            }
        }
#endif
        /*
         * Idle during visible raster.
         *
         * A continuously spinning main loop measurably disturbs the CPU
         * bit-bang scanout. TIM4 interrupts every raster line, so the CPU
         * still wakes frequently enough for USB, buttons and housekeeping.
         */
        if (current_line < VSYNC_START)
        {
            __WFI();
        }
    }
}

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    /*
     * HSE 8 MHz -> SYSCLK 168 MHz, USB 48 MHz.
     *
     * PLL:
     *   VCO = 8 / 8 * 336 = 336 MHz
     *   SYSCLK = 336 / 2 = 168 MHz
     *   USB = 336 / 7 = 48 MHz
     */
    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    RCC_OscInitStruct.HSEState = RCC_HSE_ON;
    RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
    RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    RCC_OscInitStruct.PLL.PLLM = 8;
    RCC_OscInitStruct.PLL.PLLN = 336;
    RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
    RCC_OscInitStruct.PLL.PLLQ = 7;

    if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
    {
        while (1)
        {
            IWDG->KR = 0xAAAA;
        }
    }

    RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                                  RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
    {
        while (1)
        {
            IWDG->KR = 0xAAAA;
        }
    }
}
