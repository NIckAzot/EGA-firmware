#include "usbd_cdc_if.h"
#include "usbd_core.h"
#include <string.h>

#define APP_RX_DATA_SIZE  512
#define APP_TX_DATA_SIZE  512

uint8_t UserRxBufferFS[APP_RX_DATA_SIZE];
uint8_t UserTxBufferFS[APP_TX_DATA_SIZE];

extern USBD_HandleTypeDef hUsbDeviceFS;

/*
 * SPSC ring buffer.
 *
 * Producer: USB RX callback, IRQ context.
 * Consumer: main loop.
 *
 * head/tail are monotonic 32-bit counters.
 * Ring index is (counter & USB_RX_RING_MASK).
 * This avoids the classic full/empty ambiguity.
 */
static uint8_t usb_rx_ring[USB_RX_RING_SIZE] __attribute__((aligned(4)));

volatile uint32_t usb_rx_head = 0;
volatile uint32_t usb_rx_tail = 0;

volatile uint32_t usb_rx_packets = 0;
volatile uint32_t usb_rx_bytes = 0;
volatile uint32_t usb_rx_overruns = 0;
volatile uint32_t usb_rx_dropped_bytes = 0;

volatile uint32_t usb_tx_attempts = 0;
volatile uint32_t usb_tx_success = 0;
volatile uint32_t usb_tx_busy = 0;

static int8_t CDC_Init_FS(void);
static int8_t CDC_DeInit_FS(void);
static int8_t CDC_Control_FS(uint8_t cmd, uint8_t* pbuf, uint16_t length);
static int8_t CDC_Receive_FS(uint8_t* pbuf, uint32_t *Len);

USBD_CDC_ItfTypeDef USBD_Interface_fops_FS =
{
    CDC_Init_FS,
    CDC_DeInit_FS,
    CDC_Control_FS,
    CDC_Receive_FS
};

static int8_t CDC_Init_FS(void)
{
    USBD_CDC_SetTxBuffer(&hUsbDeviceFS, UserTxBufferFS, 0);
    USBD_CDC_SetRxBuffer(&hUsbDeviceFS, UserRxBufferFS);
    return USBD_OK;
}

static int8_t CDC_DeInit_FS(void)
{
    return USBD_OK;
}

/*
 * Host-requested entry into PROGRAM FLASH.
 *
 * The host opens the CDC port at 31337 baud. CDC ignores the actual rate,
 * so this is a free side channel: SET_LINE_CODING carries dwDTERate in the
 * first four bytes, little-endian.
 *
 * Runs in USB IRQ context, so we ONLY set a flag here. The mode transition
 * is done by the main loop, and only from APP_MODE_SOURCE_MENU.
 * No buffer switching, no drawing, no SD/Flash access from this context.
 *
 * NOTE: this file is shared. The ega_unified build compiles it from
 * src/USB_Monitor/. The copy in src/USB_Stream/ is a different build.
 */
#define CDC_REQ_SET_LINE_CODING_LOCAL   0x20U
#define EGA_MAGIC_BAUD                  31337U

volatile uint8_t usb_magic_baud_seen = 0;

static int8_t CDC_Control_FS(uint8_t cmd, uint8_t* pbuf, uint16_t length)
{
    if (cmd == CDC_REQ_SET_LINE_CODING_LOCAL && pbuf != 0 && length >= 4U)
    {
        uint32_t baud = (uint32_t)pbuf[0]
                      | ((uint32_t)pbuf[1] << 8)
                      | ((uint32_t)pbuf[2] << 16)
                      | ((uint32_t)pbuf[3] << 24);

        if (baud == EGA_MAGIC_BAUD)
        {
            usb_magic_baud_seen = 1U;
        }
    }

    return USBD_OK;
}

/*
 * IMPORTANT:
 * This function runs in USB IRQ context.
 * It must be short.
 *
 * Current policy:
 *  - copy whole USB packet into ring buffer;
 *  - if there is not enough space, drop the whole packet;
 *  - never parse protocol here;
 *  - never write framebuffer here;
 *  - never touch SD/Flash/audio here.
 */
static int8_t CDC_Receive_FS(uint8_t* Buf, uint32_t *Len)
{
    uint32_t len = *Len;

    usb_rx_packets++;

    uint32_t used = usb_rx_head - usb_rx_tail;
    uint32_t free_space = USB_RX_RING_SIZE - used;

    if (len > free_space)
    {
        /*
         * Drop whole packet to avoid protocol desync.
         * PC side should handle missing ACK and resend key frame if needed.
         */
        usb_rx_overruns++;
        usb_rx_dropped_bytes += len;
    }
    else
    {
        uint32_t head = usb_rx_head;

        for (uint32_t i = 0; i < len; i++)
        {
            usb_rx_ring[(head + i) & USB_RX_RING_MASK] = Buf[i];
        }

        usb_rx_head = head + len;
        usb_rx_bytes += len;
    }

    USBD_CDC_SetRxBuffer(&hUsbDeviceFS, &Buf[0]);
    USBD_CDC_ReceivePacket(&hUsbDeviceFS);

    return USBD_OK;
}

uint8_t CDC_Transmit_FS(uint8_t* Buf, uint16_t Len)
{
    USBD_CDC_HandleTypeDef *hcdc = (USBD_CDC_HandleTypeDef*)hUsbDeviceFS.pClassData;

    if (hcdc == 0)
    {
        return USBD_FAIL;
    }

    if (hcdc->TxState != 0)
    {
        return USBD_BUSY;
    }

    USBD_CDC_SetTxBuffer(&hUsbDeviceFS, Buf, Len);
    return USBD_CDC_TransmitPacket(&hUsbDeviceFS);
}

uint32_t usb_rx_available(void)
{
    return usb_rx_head - usb_rx_tail;
}

uint32_t usb_rx_read(uint8_t *dst, uint32_t max_len)
{
    uint32_t avail = usb_rx_head - usb_rx_tail;

    if (max_len > avail)
    {
        max_len = avail;
    }

    uint32_t tail = usb_rx_tail;

    for (uint32_t i = 0; i < max_len; i++)
    {
        dst[i] = usb_rx_ring[(tail + i) & USB_RX_RING_MASK];
    }

    usb_rx_tail = tail + max_len;

    return max_len;
}

void usb_rx_reset(void)
{
    usb_rx_head = 0;
    usb_rx_tail = 0;
}

uint8_t usb_tx_send(uint8_t *buf, uint16_t len)
{
    uint8_t res;

    usb_tx_attempts++;

    res = CDC_Transmit_FS(buf, len);

    if (res == USBD_OK)
    {
        usb_tx_success++;
    }
    else if (res == USBD_BUSY)
    {
        usb_tx_busy++;
    }

    return res;
}