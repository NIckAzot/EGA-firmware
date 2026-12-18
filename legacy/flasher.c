#include "stm32f4xx.h"
#include <string.h>
#include <stdint.h>

#define PIN_LED  1
#define PIN_BEEP 2
#define SPI_CS_PORT  GPIOA
#define SPI_CS_PIN   15
#define SPI_BUS_PORT GPIOB
#define SPI_SCK_PIN  3
#define SPI_MISO_PIN 4
#define SPI_MOSI_PIN 5

static uint32_t noise_lfsr = 0xACE1u;

void delay_us(uint32_t us) {
    uint32_t count = us * 24;
    while(count--) { __NOP(); }
}

void play_tone(uint32_t freq_hz, uint32_t duration_ms) {
    if (freq_hz == 0) {
        delay_us(duration_ms * 1000);
        return;
    }
    uint32_t period_us = 1000000 / freq_hz;
    uint32_t half_period_us = period_us / 2;
    uint32_t cycles = (freq_hz * duration_ms) / 1000;
    for (uint32_t i = 0; i < cycles; i++) {
        GPIOA->BSRR = (1U << PIN_BEEP);
        delay_us(half_period_us);
        GPIOA->BSRR = (1U << (PIN_BEEP + 16));
        delay_us(half_period_us);
    }
}

void play_noise(uint32_t duration_ms) {
    uint32_t cycles = duration_ms * 7;
    for (uint32_t i = 0; i < cycles; i++) {
        unsigned bit = noise_lfsr & 1u;
        noise_lfsr >>= 1u;
        if (bit) {
            noise_lfsr ^= 0xB400u;
            GPIOA->BSRR = (1U << PIN_BEEP);
        } else {
            GPIOA->BSRR = (1U << (PIN_BEEP + 16));
        }
        uint32_t noise_pitch = 20 + (noise_lfsr % 80);
        delay_us(noise_pitch);
    }
    GPIOA->BSRR = (1U << (PIN_BEEP + 16));
}

void play_dialup_handshake(void) {
    play_tone(440, 400);
    play_tone(0, 100);
    play_tone(770, 70); play_tone(0, 30);
    play_tone(852, 70); play_tone(0, 30);
    play_tone(941, 70); play_tone(0, 30);
    play_tone(697, 70); play_tone(0, 30);
    play_tone(770, 70); play_tone(0, 200);
    play_tone(400, 500);
    play_tone(0, 400);
    play_tone(2850, 800);
    play_tone(0, 100);
    play_tone(1300, 150);
    play_tone(1700, 150);
    play_tone(1300, 150);
    play_tone(1700, 250);
    play_noise(600);
    play_tone(0, 50);
}

void play_success_jingle(void) {
    play_tone(523, 60);
    play_tone(659, 60);
    play_tone(784, 60);
    play_tone(1046, 200);
    GPIOA->BSRR = (1U << (PIN_BEEP + 16));
}

void SystemClock_Config(void) {
    RCC->CR |= RCC_CR_HSION;
    while(!(RCC->CR & RCC_CR_HSIRDY));
    RCC->CR &= ~RCC_CR_PLLON;
    while(RCC->CR & RCC_CR_PLLRDY);
    RCC->CR |= RCC_CR_HSEON;
    while(!(RCC->CR & RCC_CR_HSERDY));
    RCC->PLLCFGR = (8 << 0) | (336 << 6) | (0 << 16) | RCC_PLLCFGR_PLLSRC_HSE | (7 << 24);
    RCC->CR |= RCC_CR_PLLON;
    while(!(RCC->CR & RCC_CR_PLLRDY));
    FLASH->ACR = FLASH_ACR_LATENCY_5WS;
    RCC->CFGR = RCC_CFGR_HPRE_DIV1 | RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2 | RCC_CFGR_SW_PLL;
    while((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL);
}

void FLASH_Init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN;
    RCC->APB1ENR |= RCC_APB1ENR_SPI3EN;
    SPI_CS_PORT->MODER &= ~(3U << (SPI_CS_PIN * 2));
    SPI_CS_PORT->MODER |= (1U << (SPI_CS_PIN * 2));
    SPI_CS_PORT->OSPEEDR |= (3U << (SPI_CS_PIN * 2));
    SPI_CS_PORT->BSRR = (1U << SPI_CS_PIN);
    uint32_t pins[3] = {SPI_SCK_PIN, SPI_MISO_PIN, SPI_MOSI_PIN};
    for (int i = 0; i < 3; i++) {
        SPI_BUS_PORT->MODER &= ~(3U << (pins[i] * 2));
        SPI_BUS_PORT->MODER |= (2U << (pins[i] * 2));
        SPI_BUS_PORT->OSPEEDR |= (3U << (pins[i] * 2));
        SPI_BUS_PORT->PUPDR &= ~(3U << (pins[i] * 2));
        SPI_BUS_PORT->PUPDR |= (1U << (pins[i] * 2));
        SPI_BUS_PORT->AFR[0] &= ~(0xFU << (pins[i] * 4));
        SPI_BUS_PORT->AFR[0] |= (6U << (pins[i] * 4));
    }
    SPI3->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | (3U << 3) | SPI_CR1_SPE;
}

uint8_t SPI_TxRx(uint8_t data) {
    while(!(SPI3->SR & SPI_SR_TXE));
    SPI3->DR = data;
    while(!(SPI3->SR & SPI_SR_RXNE));
    return SPI3->DR;
}

void FLASH_WriteEnable(void) {
    SPI_CS_PORT->BSRR = (1U << (SPI_CS_PIN + 16));
    SPI_TxRx(0x06);
    SPI_CS_PORT->BSRR = (1U << SPI_CS_PIN);
}

void FLASH_WaitReady(void) {
    uint8_t status = 0;
    do {
        SPI_CS_PORT->BSRR = (1U << (SPI_CS_PIN + 16));
        SPI_TxRx(0x05);
        status = SPI_TxRx(0xFF);
        SPI_CS_PORT->BSRR = (1U << SPI_CS_PIN);
    } while (status & 0x01);
}

void FLASH_EraseSector(uint32_t addr) {
    FLASH_WriteEnable();
    SPI_CS_PORT->BSRR = (1U << (SPI_CS_PIN + 16));
    SPI_TxRx(0x20);
    SPI_TxRx((addr >> 16) & 0xFF);
    SPI_TxRx((addr >> 8) & 0xFF);
    SPI_TxRx(addr & 0xFF);
    SPI_CS_PORT->BSRR = (1U << SPI_CS_PIN);
    FLASH_WaitReady();
}

void FLASH_WritePage(uint32_t addr, uint8_t* data, uint16_t len) {
    FLASH_WriteEnable();
    SPI_CS_PORT->BSRR = (1U << (SPI_CS_PIN + 16));
    SPI_TxRx(0x02);
    SPI_TxRx((addr >> 16) & 0xFF);
    SPI_TxRx((addr >> 8) & 0xFF);
    SPI_TxRx(addr & 0xFF);
    for (uint16_t i = 0; i < len; i++) {
        SPI_TxRx(data[i]);
    }
    SPI_CS_PORT->BSRR = (1U << SPI_CS_PIN);
    FLASH_WaitReady();
}

void USART1_Init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
    GPIOA->MODER &= ~((3U << (9 * 2)) | (3U << (10 * 2)));
    GPIOA->MODER |= ((2U << (9 * 2)) | (2U << (10 * 2)));
    GPIOA->OSPEEDR |= ((3U << (9 * 2)) | (3U << (10 * 2)));
    GPIOA->AFR[1] &= ~((0xFU << ((9 - 8) * 4)) | (0xFU << ((10 - 8) * 4)));
    GPIOA->AFR[1] |= ((7U << ((9 - 8) * 4)) | (7U << ((10 - 8) * 4)));
    GPIOA->PUPDR &= ~(3U << (10 * 2));
    GPIOA->PUPDR |= (1U << (10 * 2));
    USART1->BRR = 0x5B; // 921600 бод при 84 МГц
    USART1->CR1 |= USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
}

uint8_t UART1_RxByte(void) {
    while (!(USART1->SR & USART_SR_RXNE));
    return (uint8_t)(USART1->DR & 0xFF);
}

void UART1_TxByte(uint8_t data) {
    while (!(USART1->SR & USART_SR_TXE));
    USART1->DR = data;
}

static uint8_t sector_buf[4096] __attribute__((aligned(4)));

int main(void) {
    SystemClock_Config();
    FLASH_Init();
    USART1_Init();
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    GPIOA->MODER &= ~((3U << (PIN_LED * 2)) | (3U << (PIN_BEEP * 2)));
    GPIOA->MODER |= ((1U << (PIN_LED * 2)) | (1U << (PIN_BEEP * 2)));
    uint32_t current_address = 0;
    GPIOA->BSRR = (1U << PIN_LED);
    
    while (1) {
        uint8_t command = UART1_RxByte();
        
        if (command == 'I') {
            SPI_CS_PORT->BSRR = (1U << (SPI_CS_PIN + 16));
            SPI_TxRx(0x9F);
            uint8_t m_id = SPI_TxRx(0xFF);
            uint8_t mem_type = SPI_TxRx(0xFF);
            uint8_t capacity = SPI_TxRx(0xFF);
            SPI_CS_PORT->BSRR = (1U << SPI_CS_PIN);
            UART1_TxByte(m_id);
            UART1_TxByte(mem_type);
            UART1_TxByte(capacity);
        }
        else if (command == 'C') {
            current_address = 0;
            UART1_TxByte('O');
            play_dialup_handshake();
            UART1_TxByte('D'); // ← ИСПРАВЛЕНИЕ: отправляем 'D' после звука
        }
        else if (command == 'W') {
            uint8_t page_buf[256];
            for (int i = 0; i < 256; i++) {
                page_buf[i] = UART1_RxByte();
            }
            if ((current_address % 4096) == 0) {
                GPIOA->BSRR = (1U << (PIN_LED + 16));
                FLASH_EraseSector(current_address);
                GPIOA->BSRR = (1U << PIN_LED);
            }
            FLASH_WritePage(current_address, page_buf, 256);
            current_address += 256;
            play_noise(1);
            UART1_TxByte('K');
        }
        else if (command == 'R') {
            SPI_CS_PORT->BSRR = (1U << (SPI_CS_PIN + 16));
            SPI_TxRx(0x03);
            SPI_TxRx((current_address >> 16) & 0xFF);
            SPI_TxRx((current_address >> 8) & 0xFF);
            SPI_TxRx(current_address & 0xFF);
            for (int i = 0; i < 256; i++) {
                UART1_TxByte(SPI_TxRx(0xFF));
            }
            SPI_CS_PORT->BSRR = (1U << SPI_CS_PIN);
            current_address += 256;
        }
        else if (command == 'P') {
            UART1_TxByte('O');
            uint8_t wash = UART1_RxByte();
            uint8_t stats = UART1_RxByte();
            SPI_CS_PORT->BSRR = (1U << (SPI_CS_PIN + 16));
            SPI_TxRx(0x03);
            SPI_TxRx(0x00); SPI_TxRx(0x00); SPI_TxRx(0x00);
            for (int i = 0; i < 4096; i++) {
                sector_buf[i] = SPI_TxRx(0xFF);
            }
            SPI_CS_PORT->BSRR = (1U << SPI_CS_PIN);
            sector_buf[28] = wash;
            sector_buf[29] = stats;
            GPIOA->BSRR = (1U << (PIN_LED + 16));
            FLASH_EraseSector(0);
            for (int page = 0; page < 16; page++) {
                FLASH_WritePage(page * 256, &sector_buf[page * 256], 256);
            }
            GPIOA->BSRR = (1U << PIN_LED);
            play_success_jingle();
            UART1_TxByte('K');
        }
    }
}