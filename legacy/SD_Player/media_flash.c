#include "media.h"
#include "media_backends.h"
#include "stm32f4xx.h"

#include <string.h>

// ============================================================================
// SPI Flash pins, same as original working player.c
// ============================================================================

#define SPI_CS_PORT     GPIOA
#define SPI_CS_PIN      15

#define SPI_BUS_PORT    GPIOB
#define SPI_SCK_PIN     3
#define SPI_MISO_PIN    4
#define SPI_MOSI_PIN    5

#define FLASH_FILE_NAME "FLASH.BIN"

static int flash_ready = 0;
static int flash_opened = 0;
static uint32_t flash_audio_pos = 0;

// ============================================================================
// Low-level SPI
// ============================================================================

static inline void flash_cs_low(void)
{
    SPI_CS_PORT->BSRR = (1U << (SPI_CS_PIN + 16));
}

static inline void flash_cs_high(void)
{
    SPI_CS_PORT->BSRR = (1U << SPI_CS_PIN);
}

static uint8_t spi_tx_rx(uint8_t d)
{
    while (!(SPI1->SR & SPI_SR_TXE))
    {
        __NOP();
    }

    SPI1->DR = d;

    while (!(SPI1->SR & SPI_SR_RXNE))
    {
        __NOP();
    }

    return (uint8_t)SPI1->DR;
}

static uint8_t spi_rx(void)
{
    while (!(SPI1->SR & SPI_SR_TXE))
    {
        __NOP();
    }

    SPI1->DR = 0xFF;

    while (!(SPI1->SR & SPI_SR_RXNE))
    {
        __NOP();
    }

    return (uint8_t)SPI1->DR;
}

static void flash_read_command(uint32_t addr)
{
    flash_cs_low();

    spi_tx_rx(0x03);                 // Read command
    spi_tx_rx((addr >> 16) & 0xFF);  // Address 23:16
    spi_tx_rx((addr >> 8) & 0xFF);   // Address 15:8
    spi_tx_rx(addr & 0xFF);          // Address 7:0
}

// ============================================================================
// Init
// ============================================================================

media_source_t media_flash_init(void)
{
    if (flash_ready)
    {
        return MEDIA_FLASH;
    }

    // Clocks
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN;
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;

    // CS as output, high
    SPI_CS_PORT->MODER =
        (SPI_CS_PORT->MODER & ~(3U << (SPI_CS_PIN * 2U))) |
        (1U << (SPI_CS_PIN * 2U));

    SPI_CS_PORT->OSPEEDR |= (3U << (SPI_CS_PIN * 2U));
    flash_cs_high();

    // SCK / MISO / MOSI as AF5
    uint32_t pins[] = {SPI_SCK_PIN, SPI_MISO_PIN, SPI_MOSI_PIN};

    for (int i = 0; i < 3; i++)
    {
        uint32_t pin = pins[i];

        SPI_BUS_PORT->MODER =
            (SPI_BUS_PORT->MODER & ~(3U << (pin * 2U))) |
            (2U << (pin * 2U));

        SPI_BUS_PORT->OSPEEDR |= (3U << (pin * 2U));

        SPI_BUS_PORT->PUPDR =
            (SPI_BUS_PORT->PUPDR & ~(3U << (pin * 2U))) |
            (1U << (pin * 2U));

        SPI_BUS_PORT->AFR[0] =
            (SPI_BUS_PORT->AFR[0] & ~(0xFU << (pin * 4U))) |
            (5U << (pin * 4U));
    }

    // SPI1 master, software NSS managed manually, enabled.
    // Same configuration as original working player.c.
    SPI1->CR1 =
        SPI_CR1_MSTR |
        SPI_CR1_SSM |
        SPI_CR1_SSI |
        (0U << 3) |
        SPI_CR1_SPE;

    // Try to read JEDEC ID: 0x9F
    flash_cs_low();
    spi_tx_rx(0x9F);

    uint32_t id = 0;
    id |= (uint32_t)spi_rx() << 16;
    id |= (uint32_t)spi_rx() << 8;
    id |= (uint32_t)spi_rx();

    flash_cs_high();

    // If flash is absent, MISO often stays pulled high or low:
    // 0xFFFFFF or 0x000000. Treat those as failure.
    if (id == 0x000000U || id == 0xFFFFFFU)
    {
        return MEDIA_NONE;
    }

    flash_ready = 1;
    return MEDIA_FLASH;
}

// ============================================================================
// Scan
// ============================================================================

int media_flash_scan(media_file_t *files, int max_files)
{
    if (!flash_ready)
    {
        return 0;
    }

    if (files == 0 || max_files <= 0)
    {
        return 1;
    }

    strncpy(files[0].name, FLASH_FILE_NAME, 12);
    files[0].name[12] = '\0';
    files[0].size = 0;

    return 1;
}

// ============================================================================
// Open / close
// ============================================================================

int media_flash_open(int index)
{
    if (!flash_ready)
    {
        return -1;
    }

    if (index != 0)
    {
        return -1;
    }

    media_flash_close();

    flash_opened = 1;
    flash_audio_pos = 0;

    return 0;
}

void media_flash_close(void)
{
    flash_opened = 0;
    flash_audio_pos = 0;

    // Make sure CS is not left low.
    flash_cs_high();
}

// ============================================================================
// Video read
// ============================================================================

int media_flash_read_at(uint32_t offset, void *buf, uint32_t len)
{
    if (!flash_opened)
    {
        return -1;
    }

    if (len == 0)
    {
        return 0;
    }

    uint8_t *p = (uint8_t *)buf;

    flash_read_command(offset);

    for (uint32_t i = 0; i < len; i++)
    {
        p[i] = spi_rx();
    }

    flash_cs_high();

    return (int)len;
}

// ============================================================================
// Audio read
// ============================================================================

int media_flash_audio_seek(uint32_t offset)
{
    if (!flash_opened)
    {
        return -1;
    }

    flash_audio_pos = offset;
    return 0;
}

int media_flash_audio_read(void *buf, uint32_t len)
{
    if (!flash_opened)
    {
        return -1;
    }

    if (len == 0)
    {
        return 0;
    }

    uint8_t *p = (uint8_t *)buf;

    flash_read_command(flash_audio_pos);

    for (uint32_t i = 0; i < len; i++)
    {
        p[i] = spi_rx();
    }

    flash_cs_high();

    flash_audio_pos += len;

    return (int)len;
}

// ============================================================================
// Filename
// ============================================================================

const char* media_flash_get_filename(void)
{
    if (flash_opened)
    {
        return FLASH_FILE_NAME;
    }

    return "";
}