#include "stm32f4xx_hal.h"
#include "usbd_core.h"
#include "usbd_desc.h"
#include "usbd_cdc.h"
#include "usbd_cdc_if.h"

#include <string.h>
#include <stdio.h>
#include "term_text.h"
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

/*
 * Diagnostic override: force automatic STATS off regardless of build flags.
 * Restore to 1 or remove this block after the test.
 */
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
        process_byte(b);
    }
}
static void usb_process_rx_term(void)
{
    uint8_t b;

    while (usb_rx_read(&b, 1u) == 1u)
    {
        term_in((char)b);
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

    write_buf = frame_b;
    pending_buf = 0;

    if (g_boot_mode == 0U)
    {
        disp_buf = frame_a;
    }
    else
    {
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
    if (g_boot_mode == 0U)
    {
        send_stats();
    }
#endif

    if (g_boot_mode != 0U)
    {
        clear_screen();
        print_str("USB TERMINAL T2\r\n> ");
        redraw_all();
        terminal_redraw();
    }

    while (1)
    {
        IWDG->KR = 0xAAAA;

        if (g_boot_mode == 0U)
        {
            usb_process_rx();
            try_publish_frame();
        }
        else
        {
            usb_process_rx_term();
            terminal_redraw();
        }

        tx_try();

#if USB_SEND_STATS
        if (g_boot_mode == 0U &&
            (HAL_GetTick() - stat_last_tick) >= 1000u)
        {
            stat_last_tick = HAL_GetTick();

            if (((uint8_t)((tx_q_head + 1u) % TXQ_SLOTS)) != tx_q_tail)
            {
                send_stats();
            }
        }
#endif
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
