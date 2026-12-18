#include "stm32f4xx_hal.h"
#include "usbd_core.h"
#include "usbd_desc.h"
#include "usbd_cdc.h"
#include "usbd_cdc_if.h"

#include <string.h>
#include <stdio.h>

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
 * Simple binary packet protocol.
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
 *
 * This is intentionally not a struct, to avoid alignment/padding issues.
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

#ifndef USB_SEND_STATS
#define USB_SEND_STATS 1
#endif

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

#define TXQ_SLOTS 8
#define TXQ_MAX   256

static uint8_t  tx_q_buf[TXQ_SLOTS][TXQ_MAX];
static uint16_t tx_q_len[TXQ_SLOTS];
static uint8_t  tx_q_head = 0;
static uint8_t  tx_q_tail = 0;

volatile uint32_t usb_tx_q_dropped = 0;

static uint32_t stat_ping;
static uint32_t stat_stress;
static uint32_t stat_frame_full;
static uint32_t stat_unknown;
static uint32_t stat_payload_bytes;

static uint32_t stat_last_tick;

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
        /* Queue full. Drop packet. */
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
        /*
         * Host has not consumed previous IN packet yet.
         * Keep queue entry and retry later.
         */
    }
    else
    {
        /*
         * Hard failure. Drop this queued packet to avoid permanent stall.
         */
        usb_tx_q_dropped++;
        tx_q_tail = (uint8_t)((tx_q_tail + 1u) % TXQ_SLOTS);
    }
}
static uint8_t tx_queue_has_space(void)
{
    uint8_t next = (uint8_t)((tx_q_head + 1u) % TXQ_SLOTS);
    return (next != tx_q_tail) ? 1u : 0u;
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
    buf[3] = 0u;              /* flags */
    buf[4] = (uint8_t)(seq & 0xFFu);
    buf[5] = (uint8_t)((seq >> 8) & 0xFFu);
    buf[6] = 4u;              /* payload length */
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
                 "RX p=%lu b=%lu ov=%lu drop=%lu avail=%lu "
                 "TX ok=%lu att=%lu busy=%lu qdr=%lu "
                 "PKT ping=%lu stress=%lu frame=%lu unk=%lu bytes=%lu\r\n",
                 (unsigned long)usb_rx_packets,
                 (unsigned long)usb_rx_bytes,
                 (unsigned long)usb_rx_overruns,
                 (unsigned long)usb_rx_dropped_bytes,
                 (unsigned long)usb_rx_available(),
                 (unsigned long)usb_tx_success,
                 (unsigned long)usb_tx_attempts,
                 (unsigned long)usb_tx_busy,
                 (unsigned long)usb_tx_q_dropped,
                 (unsigned long)stat_ping,
                 (unsigned long)stat_stress,
                 (unsigned long)stat_frame_full,
                 (unsigned long)stat_unknown,
                 (unsigned long)stat_payload_bytes);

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
            stat_frame_full++;

            /*
             * Milestone 0:
             * We only verify that a full frame-sized payload can be received.
             * No framebuffer is touched yet.
             */
            send_ack(pkt_type, pkt_seq, 0u, (uint16_t)pkt_payload_len);
            break;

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
                /*
                 * Possible repeated 0xAA.
                 * Keep waiting for 0x55.
                 */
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
                    /*
                     * Too large. Skip its payload to avoid false resync.
                     */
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

int main(void)
{
    HAL_Init();
    SystemClock_Config();

    USBD_Init(&hUsbDeviceFS, &FS_Desc, 0);
    USBD_RegisterClass(&hUsbDeviceFS, &USBD_CDC);
    USBD_CDC_RegisterInterface(&hUsbDeviceFS, &USBD_Interface_fops_FS);
    USBD_Start(&hUsbDeviceFS);

    stat_last_tick = HAL_GetTick();

    /*
     * Optional hello packet.
     * PC can ignore it or use it to confirm link.
     */
    {
        uint8_t hello_payload[] = "USB STREAM OK";
        uint8_t pkt[8 + sizeof(hello_payload)];

        pkt[0] = PKT_MAGIC0;
        pkt[1] = PKT_MAGIC1;
        pkt[2] = PKT_TYPE_STATS;
        pkt[3] = 0u;
        pkt[4] = 0u;
        pkt[5] = 0u;
        pkt[6] = (uint8_t)(sizeof(hello_payload) & 0xFFu);
        pkt[7] = (uint8_t)((sizeof(hello_payload) >> 8) & 0xFFu);

        memcpy(&pkt[8], hello_payload, sizeof(hello_payload));

        tx_queue(pkt, (uint16_t)(8 + sizeof(hello_payload)));
    }

    while (1)
    {
        usb_process_rx();
        tx_try();

#if USB_SEND_STATS
        if ((HAL_GetTick() - stat_last_tick) >= 1000u)
        {
            stat_last_tick = HAL_GetTick();

            if (tx_queue_has_space())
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

    /* Внешний кварц 8 МГц -> 168 МГц SYSCLK и 48 МГц USB */
    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    RCC_OscInitStruct.HSEState = RCC_HSE_ON;
    RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
    RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    RCC_OscInitStruct.PLL.PLLM = 8;
    RCC_OscInitStruct.PLL.PLLN = 336;
    RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
    RCC_OscInitStruct.PLL.PLLQ = 7; // 336 / 7 = 48 МГц строго для USB
    HAL_RCC_OscConfig(&RCC_OscInitStruct);

    RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                                  RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;
    HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5);
}