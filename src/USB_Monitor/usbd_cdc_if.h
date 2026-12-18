#ifndef __USBD_CDC_IF_H__
#define __USBD_CDC_IF_H__

#include "usbd_cdc.h"
#include <stdint.h>

extern USBD_CDC_ItfTypeDef USBD_Interface_fops_FS;

uint8_t CDC_Transmit_FS(uint8_t* Buf, uint16_t Len);

/*
 * USB RX ring buffer.
 *
 * This buffer is filled from USB IRQ context and consumed from main loop.
 * It must be small enough not to hurt later integration, but large enough
 * for Full-Speed CDC bursts.
 *
 * 16384 bytes = 16 KiB.
 */
#define USB_RX_RING_SIZE 16384u
#define USB_RX_RING_MASK (USB_RX_RING_SIZE - 1u)

extern volatile uint32_t usb_rx_head;
extern volatile uint32_t usb_rx_tail;

extern volatile uint32_t usb_rx_packets;
extern volatile uint32_t usb_rx_bytes;
extern volatile uint32_t usb_rx_overruns;
extern volatile uint32_t usb_rx_dropped_bytes;

extern volatile uint32_t usb_tx_attempts;
extern volatile uint32_t usb_tx_success;
extern volatile uint32_t usb_tx_busy;

uint32_t usb_rx_available(void);
uint32_t usb_rx_read(uint8_t *dst, uint32_t max_len);
void usb_rx_reset(void);

uint8_t usb_tx_send(uint8_t *buf, uint16_t len);

#endif /* __USBD_CDC_IF_H__ */