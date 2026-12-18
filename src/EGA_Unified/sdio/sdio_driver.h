
//sdio_driver.h
#ifndef SDIO_DRIVER_H
#define SDIO_DRIVER_H

#include "stm32f4xx.h"
#include <stdint.h>

typedef enum {
    SD_OK = 0,
    SD_ERROR_CMD0,
    SD_ERROR_CMD8,
    SD_ERROR_ACMD41,
    SD_ERROR_CMD2,
    SD_ERROR_CMD3,
    SD_ERROR_CMD7,
    SD_ERROR_CMD16,
    SD_ERROR_ACMD6,
    SD_ERROR_READ,
    SD_ERROR_TIMEOUT
} SD_Status;

SD_Status SD_Init(void);
SD_Status SD_ReadBlock(uint32_t block_addr, uint8_t *buffer, uint32_t block_size);
SD_Status SD_WriteBlock(uint32_t block_addr, const uint8_t *buffer, uint32_t block_size);
uint32_t SD_GetCardSize(void);
uint8_t SD_IsSDHC(void);
void SD_Deinit(void);
/* Diagnostics: which read path is actually serving blocks. */
uint32_t SD_GetDmaOkCount(void);
uint32_t SD_GetDmaFailCount(void);
#endif