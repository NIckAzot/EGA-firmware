#include "sdio_driver.h"
#include <string.h>

static uint8_t is_sdhc = 0;
static uint32_t card_rca = 0;
static uint8_t sd_initialized = 0;

static void delay_ms(uint32_t ms) {
    for (uint32_t i = 0; i < ms * 14000; i++) __NOP();
}

static void sdio_send_cmd(uint8_t cmd, uint32_t arg, uint8_t response_type) {
    SDIO->ICR = 0x00FFFFFF;
    SDIO->ARG = arg;
    SDIO->CMD = (cmd << 0) | (response_type << 6) | (1 << 10);
}

static uint32_t sdio_get_resp(void) {
    return SDIO->RESP1;
}

static int sdio_wait_cmd(uint32_t timeout_us) {
    volatile uint32_t count = timeout_us * 10; 
    while (count--) {
        if (SDIO->STA & (SDIO_STA_CMDREND | SDIO_STA_CTIMEOUT | 
                         SDIO_STA_CCRCFAIL | SDIO_STA_CMDSENT)) {
            return 1;
        }
    }
    return 0;
}

// ============================================================================
// Инициализация SD-карты
// Эта функция служит одновременно и тестом на присутствие карты.
// Если карты нет, команды таймаутят, и функция вернет ошибку.
// ============================================================================
SD_Status SD_Init(void) {
    // Если уже инициализировано, выходим.
    // Важно: этот флаг сбрасывается только в SD_Deinit().
    if (sd_initialized) return SD_OK;

    // Пауза для стабилизации питания новой карты
    delay_ms(500);

    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOCEN | RCC_AHB1ENR_GPIODEN;
    RCC->APB2ENR |= RCC_APB2ENR_SDIOEN;
    delay_ms(10);

    // Настройка пинов PC8-PC12 и PD2 в режим AF12 (SDIO)
    uint32_t pins_c[] = {8, 9, 10, 11, 12};
    for (int i = 0; i < 5; i++) {
        uint32_t pin = pins_c[i];
        GPIOC->MODER &= ~(3U << (pin * 2));
        GPIOC->MODER |= (2U << (pin * 2));
        GPIOC->OSPEEDR |= (3U << (pin * 2));
        GPIOC->PUPDR &= ~(3U << (pin * 2));
        GPIOC->PUPDR |= (1U << (pin * 2));
        
        if (pin < 8) {
            GPIOC->AFR[0] &= ~(0xFU << (pin * 4));
            GPIOC->AFR[0] |= (0xC << (pin * 4));
        } else {
            GPIOC->AFR[1] &= ~(0xFU << ((pin - 8) * 4));
            GPIOC->AFR[1] |= (0xC << ((pin - 8) * 4));
        }
    }
    
    GPIOD->MODER &= ~(3U << (2 * 2));
    GPIOD->MODER |= (2U << (2 * 2));
    GPIOD->OSPEEDR |= (3U << (2 * 2));
    GPIOD->PUPDR &= ~(3U << (2 * 2));
    GPIOD->PUPDR |= (1U << (2 * 2));
    GPIOD->AFR[0] &= ~(0xFU << (2 * 4));
    GPIOD->AFR[0] |= (0xC << (2 * 4));

    SDIO->POWER = 0x00;
    delay_ms(50);
    
    // Старт на низкой частоте (~400 кГц), 1-битный режим
    SDIO->CLKCR = (118 << 0) | (1 << 8); 
    SDIO->POWER = 0x03;
    delay_ms(500);

    // CMD0 с повторными попытками
    int cmd0_attempts = 0;
    while (cmd0_attempts < 3) {
        sdio_send_cmd(0, 0, 0);
        if (sdio_wait_cmd(200)) break;
        cmd0_attempts++;
        delay_ms(50);
    }
    if (cmd0_attempts == 3) {
        // Карта не отвечает на CMD0 -> Ее нет или контакт плохой
        SD_Deinit(); // Очищаем флаги, чтобы следующая попытка была чистой
        return SD_ERROR_CMD0;
    }
    SDIO->ICR = 0x00FFFFFF;
    delay_ms(10);

    // CMD8
    sdio_send_cmd(8, 0x1AA, 1);
    if (!sdio_wait_cmd(200)) {
        // Старая карта или ошибка связи
        SD_Deinit();
        return SD_ERROR_CMD8;
    } else {
        uint32_t cmd8_resp = sdio_get_resp();
        SDIO->ICR = 0x00FFFFFF;
        if ((cmd8_resp & 0xFFF) != 0x1AA) {
            SD_Deinit();
            return SD_ERROR_CMD8;
        }
    }

    // ACMD41
    uint32_t ocr = 0;
    for (int i = 0; i < 200; i++) {
        sdio_send_cmd(55, 0, 1);
        if (!sdio_wait_cmd(200)) continue;
        uint32_t cmd55_resp = sdio_get_resp();
        SDIO->ICR = 0x00FFFFFF;
        
        if (!(cmd55_resp & (1U << 5))) continue;
        
        sdio_send_cmd(41, 0x40FF8000, 1);
        if (!sdio_wait_cmd(200)) continue;
        ocr = sdio_get_resp();
        SDIO->ICR = 0x00FFFFFF;
        
        if (ocr & (1U << 31)) break;
        delay_ms(10);
    }
    
    if (!(ocr & (1U << 31))) {
        SD_Deinit();
        return SD_ERROR_ACMD41;
    }
    
    is_sdhc = (ocr & (1U << 30)) ? 1 : 0;

    // CMD2
    sdio_send_cmd(2, 0, 2);
    if (!sdio_wait_cmd(200)) {
        SD_Deinit();
        return SD_ERROR_CMD2;
    }
    SDIO->ICR = 0x00FFFFFF;
    delay_ms(10);

    // CMD3
    sdio_send_cmd(3, 0, 1);
    if (!sdio_wait_cmd(200)) {
        SD_Deinit();
        return SD_ERROR_CMD3;
    }
    card_rca = (sdio_get_resp() >> 16) & 0xFFFF;
    SDIO->ICR = 0x00FFFFFF;
    
    if (card_rca == 0) {
        SD_Deinit();
        return SD_ERROR_CMD3;
    }

    delay_ms(100);

    // CMD7
    sdio_send_cmd(7, card_rca << 16, 1);
    if (!sdio_wait_cmd(200)) {
        SD_Deinit();
        return SD_ERROR_CMD7;
    }
    SDIO->ICR = 0x00FFFFFF;
    delay_ms(100);

    // CMD16
    sdio_send_cmd(16, 512, 1);
    if (!sdio_wait_cmd(200)) {
        SD_Deinit();
        return SD_ERROR_CMD16;
    }
    SDIO->ICR = 0x00FFFFFF;

    // ПОВЫШАЕМ частоту до ~6.8 МГц, оставляем 1-битный режим
    SDIO->CLKCR = (6 << 0) | (1 << 8); 
    delay_ms(100);

    sd_initialized = 1;
    return SD_OK;
}

SD_Status SD_ReadBlock(uint32_t block_addr, uint8_t *buffer, uint32_t block_size) {
    if (!sd_initialized) return SD_ERROR_READ; // Защита от чтения без инициализации
    
    uint32_t addr = is_sdhc ? block_addr : (block_addr * 512);
    
    SDIO->DTIMER = 0x00FFFFFF;
    SDIO->DLEN = 512;
    SDIO->DCTRL = (9 << 4) | (1 << 1) | (1 << 0);

    sdio_send_cmd(17, addr, 1);
    
    uint32_t timeout = 0;
    while (!(SDIO->STA & (SDIO_STA_CMDREND | SDIO_STA_CTIMEOUT | SDIO_STA_CCRCFAIL))) {
        timeout++;
        if (timeout > 1000000) {
            SDIO->DCTRL = 0;
            return SD_ERROR_READ;
        }
    }
    SDIO->ICR = 0x00FFFFFF;

    if (SDIO->STA & SDIO_STA_CTIMEOUT) {
        SDIO->DCTRL = 0;
        return SD_ERROR_READ;
    }

    uint32_t *buf32 = (uint32_t *)buffer;
    uint32_t count = 0;
    timeout = 0;
    
    while (count < 128) {
        if (SDIO->STA & SDIO_STA_RXDAVL) {
            buf32[count++] = SDIO->FIFO;
            timeout = 0;
        } else {
            timeout++;
            if (timeout > 10000000) {
                SDIO->ICR = 0x00FFFFFF;
                SDIO->DCTRL = 0;
                return SD_ERROR_TIMEOUT;
            }
        }
        
        if (SDIO->STA & (SDIO_STA_DCRCFAIL | SDIO_STA_DTIMEOUT | SDIO_STA_RXOVERR)) {
            SDIO->ICR = 0x00FFFFFF;
            SDIO->DCTRL = 0;
            return SD_ERROR_READ;
        }
    }

    timeout = 0;
    while (!(SDIO->STA & SDIO_STA_DBCKEND)) {
        timeout++;
        if (timeout > 10000000) {
            SDIO->ICR = 0x00FFFFFF;
            SDIO->DCTRL = 0;
            return SD_ERROR_TIMEOUT;
        }
    }

    SDIO->ICR = 0x00FFFFFF;
    SDIO->DCTRL = 0;
    return SD_OK;
}

SD_Status SD_WriteBlock(uint32_t block_addr, const uint8_t *buffer, uint32_t block_size) {
    return SD_ERROR_READ;
}

uint32_t SD_GetCardSize(void) { return 0; }
uint8_t SD_IsSDHC(void) { return is_sdhc; }

void SD_Deinit(void)
{
    SDIO->DCTRL = 0;
    SDIO->CLKCR = 0;
    SDIO->POWER = 0x00;
    sd_initialized = 0;
    is_sdhc = 0;
    card_rca = 0;
}