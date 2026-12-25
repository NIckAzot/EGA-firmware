
//sdio_driver.c
#include "sdio_driver.h"
#include <string.h>

static uint8_t is_sdhc = 0;
static uint32_t card_rca = 0;
static uint8_t sd_initialized = 0;

/*
 * Real time base from DWT CYCCNT, independent of the -O level.
 *
 * The old loop counters were calibrated at -O0: timeout_us*10 gave only
 * ~298 us for a 200 us request, while CMD8 at 400 kHz needs ~240 us on the
 * wire plus card processing. Under -Os the same loop collapses ~10x.
 *
 * Enabled lazily and WITHOUT resetting CYCCNT: player_engine.c uses the
 * same counter for frame timing, a reset here would corrupt it.
 * Unsigned subtraction below is wrap-safe (counter wraps every ~25.5 s).
 */
static void sdio_timebase_ensure(void) {
    if (!(DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk)) {
        CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
        DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    }
}

static void delay_ms(uint32_t ms) {
    sdio_timebase_ensure();
    uint32_t start = DWT->CYCCNT;
    uint32_t budget = ms * (SystemCoreClock / 1000U);
    while ((DWT->CYCCNT - start) < budget) { __NOP(); }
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
    sdio_timebase_ensure();
    uint32_t start  = DWT->CYCCNT;
    uint32_t budget = timeout_us * (SystemCoreClock / 1000000U);
    do {
        if (SDIO->STA & (SDIO_STA_CMDREND | SDIO_STA_CTIMEOUT |
                         SDIO_STA_CCRCFAIL | SDIO_STA_CMDSENT)) {
            return 1;
        }
        __asm volatile (".rept 12\n\tnop\n\t.endr");
    } while ((DWT->CYCCNT - start) < budget);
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
        if (sdio_wait_cmd(2000)) break;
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
    if (!sdio_wait_cmd(2000)) {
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
        if (!sdio_wait_cmd(2000)) continue;
        uint32_t cmd55_resp = sdio_get_resp();
        SDIO->ICR = 0x00FFFFFF;
        
        if (!(cmd55_resp & (1U << 5))) continue;
        
        sdio_send_cmd(41, 0x40FF8000, 1);
        if (!sdio_wait_cmd(2000)) continue;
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
    if (!sdio_wait_cmd(2000)) {
        SD_Deinit();
        return SD_ERROR_CMD2;
    }
    SDIO->ICR = 0x00FFFFFF;
    delay_ms(10);

    // CMD3
    sdio_send_cmd(3, 0, 1);
    if (!sdio_wait_cmd(2000)) {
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
    if (!sdio_wait_cmd(2000)) {
        SD_Deinit();
        return SD_ERROR_CMD7;
    }
    SDIO->ICR = 0x00FFFFFF;
    delay_ms(100);

    // CMD16
    sdio_send_cmd(16, 512, 1);
    if (!sdio_wait_cmd(2000)) {
        SD_Deinit();
        return SD_ERROR_CMD16;
    }
    SDIO->ICR = 0x00FFFFFF;

    /*
     * ACMD6 (SET_BUS_WIDTH): put the CARD into 4-bit mode.
     *
     * sdio_wait_cmd() returns 1 on CTIMEOUT/CCRCFAIL too, so we must check
     * CMDREND explicitly and inspect R1. Trusting it previously left the
     * controller at 4 bits while the card stayed at 1 bit.
     *
     * Safe to raise now: reads go through DMA2, the CPU is not in the FIFO
     * polling loop, so the in-flight-APB-read mechanism cannot appear.
     */
    uint8_t bus4 = 0;

    sdio_send_cmd(55, card_rca << 16, 1);
    if (sdio_wait_cmd(2000)) {
        uint32_t sta55 = SDIO->STA;
        uint32_t r55   = SDIO->RESP1;
        SDIO->ICR = 0x00FFFFFF;

        if ((sta55 & SDIO_STA_CMDREND) &&
            !(sta55 & (SDIO_STA_CTIMEOUT | SDIO_STA_CCRCFAIL)) &&
            (r55 & (1U << 5)))
        {
            sdio_send_cmd(6, 2, 1);
            if (sdio_wait_cmd(2000)) {
                uint32_t sta6 = SDIO->STA;
                uint32_t r6   = SDIO->RESP1;
                SDIO->ICR = 0x00FFFFFF;

                if ((sta6 & SDIO_STA_CMDREND) &&
                    !(sta6 & (SDIO_STA_CTIMEOUT | SDIO_STA_CCRCFAIL)) &&
                    !(r6 & (1U << 22)))
                {
                    bus4 = 1;
                }
            }
        }
    }
    SDIO->ICR = 0x00FFFFFF;
    /* 48/(1+2) = 16 MHz. 4-bit if the card accepted ACMD6, else proven 6 MHz/1-bit. */
    if (bus4) {
        SDIO->CLKCR = (1u << 0) | (1u << 8) | (1u << 11);
    } else {
        SDIO->CLKCR = (6u << 0) | (1u << 8);
    }
    delay_ms(100);

    sd_initialized = 1;
    return SD_OK;
}
/* ============================================================================
 * SD block read: DMA2 with polled fallback
 *
 * Two jitter mechanisms were measured:
 *  M1  stack push in SRAM vs DMA1 -> fixed by moving the stack to CCM.
 *  M2  TIM4 entry waits for an in-flight APB2 read from the polled FIFO loop
 *      -> the stack cannot help; the CPU must leave that loop entirely.
 *
 * DMA config matches ST HAL: FIFO enabled, INCR4 bursts, peripheral flow
 * control, very high priority. INCR4 needs a 16-byte aligned destination, so
 * we always land in a bounce buffer and memcpy out. A 512-byte memcpy is
 * ~1-2 us against a ~680 us transfer, negligible.
 *
 * If DMA fails for any reason we fall back to the proven polled read, so the
 * card ALWAYS works. The counters tell us which path is really being used.
 * ============================================================================
 */

static uint32_t sd_dma_ok_count = 0;
static uint32_t sd_dma_fail_count = 0;

static uint32_t sd_bounce[128] __attribute__((aligned(16)));

uint32_t SD_GetDmaOkCount(void)   { return sd_dma_ok_count; }
uint32_t SD_GetDmaFailCount(void) { return sd_dma_fail_count; }

/* Proven polled path. Returns 1 on success. */
static int sd_read_polled(uint32_t addr, uint8_t *buffer)
{
    SDIO->DTIMER = 0x00FFFFFF;
    SDIO->DLEN   = 512;
    SDIO->DCTRL  = (9 << 4) | (1 << 1) | (1 << 0);

    sdio_send_cmd(17, addr, 1);

    uint32_t timeout = 0;
    while (!(SDIO->STA & (SDIO_STA_CMDREND | SDIO_STA_CTIMEOUT | SDIO_STA_CCRCFAIL))) {
        timeout++;
        if (timeout > 1000000) { SDIO->DCTRL = 0; return 0; }
    }
    SDIO->ICR = 0x00FFFFFF;

    if (SDIO->STA & SDIO_STA_CTIMEOUT) { SDIO->DCTRL = 0; return 0; }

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
                return 0;
            }
        }

        if (SDIO->STA & (SDIO_STA_DCRCFAIL | SDIO_STA_DTIMEOUT | SDIO_STA_RXOVERR)) {
            SDIO->ICR = 0x00FFFFFF;
            SDIO->DCTRL = 0;
            return 0;
        }
    }

    timeout = 0;
    while (!(SDIO->STA & SDIO_STA_DBCKEND)) {
        timeout++;
        if (timeout > 10000000) {
            SDIO->ICR = 0x00FFFFFF;
            SDIO->DCTRL = 0;
            return 0;
        }
    }

    SDIO->ICR = 0x00FFFFFF;
    SDIO->DCTRL = 0;
    return 1;
}

/* DMA path. Lands in sd_bounce. Returns 1 on success. */
static int sd_read_dma(uint32_t addr)
{
    uint32_t timeout;
    int ok = 0;

    RCC->AHB1ENR |= RCC_AHB1ENR_DMA2EN;
    (void)RCC->AHB1ENR;                      /* let the clock settle */

    DMA2_Stream3->CR &= ~DMA_SxCR_EN;
    while (DMA2_Stream3->CR & DMA_SxCR_EN) { }

    DMA2->LIFCR = DMA_LIFCR_CTCIF3 | DMA_LIFCR_CHTIF3 |
                  DMA_LIFCR_CTEIF3 | DMA_LIFCR_CDMEIF3 | DMA_LIFCR_CFEIF3;

    DMA2_Stream3->PAR  = (uint32_t)&SDIO->FIFO;
    DMA2_Stream3->M0AR = (uint32_t)sd_bounce;
    DMA2_Stream3->NDTR = 128u;

    DMA2_Stream3->FCR = (1u << 2) | 3u;      /* DMDIS = 1, FTH = full */

    DMA2_Stream3->CR = (4u << 25)            /* CHSEL 4 = SDIO */
                     | (1u << 23)            /* MBURST = INCR4 */
                     | (1u << 21)            /* PBURST = INCR4 */
                     | (3u << 16)            /* PL = very high */
                     | (2u << 13)            /* MSIZE = word */
                     | (2u << 11)            /* PSIZE = word */
                     | (1u << 10)            /* MINC */
                     | (1u << 5)             /* PFCTRL: SDIO owns the length */
                     | (0u << 6);            /* DIR = peripheral -> memory */

    DMA2_Stream3->CR |= DMA_SxCR_EN;

    SDIO->DTIMER = 0x00FFFFFF;
    SDIO->DLEN   = 512;
    SDIO->DCTRL  = (9u << 4) | (1u << 3) | (1u << 1) | (1u << 0);

    sdio_send_cmd(17, addr, 1);

    timeout = 0;
    while (!(SDIO->STA & (SDIO_STA_CMDREND | SDIO_STA_CTIMEOUT | SDIO_STA_CCRCFAIL))) {
        if (++timeout > 200000u) goto done;
    }
    if (SDIO->STA & (SDIO_STA_CTIMEOUT | SDIO_STA_CCRCFAIL)) goto done;
    SDIO->ICR = 0x00FFFFFF;

    timeout = 0;
    for (;;) {
        uint32_t lis = DMA2->LISR;
        uint32_t sta = SDIO->STA;

        if (lis & (DMA_LISR_TEIF3 | DMA_LISR_FEIF3)) goto done;
        if (sta & (SDIO_STA_DCRCFAIL | SDIO_STA_DTIMEOUT |
                   SDIO_STA_RXOVERR  | SDIO_STA_STBITERR)) goto done;

        if (sta & SDIO_STA_DBCKEND) { ok = 1; break; }
        if (lis & DMA_LISR_TCIF3)   { ok = 1; break; }

        if (++timeout > 2000000u) goto done;
    }

done:
    SDIO->ICR   = 0x00FFFFFF;
    SDIO->DCTRL = 0;

    DMA2_Stream3->CR &= ~DMA_SxCR_EN;
    while (DMA2_Stream3->CR & DMA_SxCR_EN) { }

    DMA2->LIFCR = DMA_LIFCR_CTCIF3 | DMA_LIFCR_CHTIF3 |
                  DMA_LIFCR_CTEIF3 | DMA_LIFCR_CDMEIF3 | DMA_LIFCR_CFEIF3;

    return ok;
}

SD_Status SD_ReadBlock(uint32_t block_addr, uint8_t *buffer, uint32_t block_size) {
    (void)block_size;                        /* CMD16 fixed it at 512 */

    if (!sd_initialized) return SD_ERROR_READ;

    uint32_t addr = is_sdhc ? block_addr : (block_addr * 512);

    if (sd_read_dma(addr)) {
        sd_dma_ok_count++;
        memcpy(buffer, sd_bounce, 512);
        return SD_OK;
    }

    sd_dma_fail_count++;
    return sd_read_polled(addr, buffer) ? SD_OK : SD_ERROR_READ;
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