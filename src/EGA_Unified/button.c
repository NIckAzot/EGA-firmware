
//button.c
#include "button.h"
#include "stm32f4xx.h"

// ============================================================================
// Конфигурация кнопки
// ============================================================================

#define BTN_PORT          GPIOA
#define BTN_PIN           0

// Кнопка замыкает пин на GND.
// Если у вас кнопка замыкает на 3.3V, поменяйте на 1.
#define BTN_PRESSED_LEVEL 0

// Известная частота ядра после SystemClock_Config(): 168 MHz.
#define BUTTON_CPU_HZ         168000000U
#define BUTTON_CYCLES_PER_MS  (BUTTON_CPU_HZ / 1000U)

// Debounce.
#define BTN_DEBOUNCE_MS   15

// Окно двойного клика для меню.
#define BTN_DOUBLE_MS     600

// Длинное нажатие.
#define BTN_LONG_MS       700

// Устаканивание пина после инициализации GPIO.
#define BTN_SETTLE_MS     50

// ============================================================================
// Debounce state
// ============================================================================

static uint8_t stable_pressed = 0;
static uint8_t candidate_pressed = 0;
static uint32_t candidate_since = 0;

// ============================================================================
// Menu click state machine
// ============================================================================

typedef enum
{
    BTN_ST_IDLE = 0,
    BTN_ST_FIRST_DOWN,
    BTN_ST_WAIT_SECOND,
    BTN_ST_SECOND_DOWN,
    BTN_ST_LONG_ACTIVE
} btn_state_t;

static btn_state_t btn_state = BTN_ST_IDLE;
static uint32_t first_down_since = 0;
static uint32_t wait_second_since = 0;

// ============================================================================
// Playback button state machine
// ============================================================================

static uint8_t pb_press_active = 0;
static uint32_t pb_press_start = 0;
static uint8_t pb_long_sent = 0;

// ============================================================================
// Time base
// ============================================================================

uint32_t button_millis(void)
{
    return DWT->CYCCNT / BUTTON_CYCLES_PER_MS;
}

// ============================================================================
// Pin read
// ============================================================================

static inline uint8_t button_read_pin_level(void)
{
    return (BTN_PORT->IDR & (1U << BTN_PIN)) ? 1U : 0U;
}

static inline uint8_t button_read_raw_pressed(void)
{
    return (button_read_pin_level() == BTN_PRESSED_LEVEL) ? 1U : 0U;
}

uint8_t button_raw_level(void)
{
    return button_read_pin_level();
}

uint8_t button_is_pressed(void)
{
    return stable_pressed;
}

// ============================================================================
// Init
// ============================================================================

void button_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;

    // PB0 input
    BTN_PORT->MODER &= ~(3U << (BTN_PIN * 2U));

    // Internal pull-up
    BTN_PORT->PUPDR &= ~(3U << (BTN_PIN * 2U));
    BTN_PORT->PUPDR |= (1U << (BTN_PIN * 2U));

    // Enable DWT cycle counter
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    // Settle pin
    {
        uint32_t t0 = button_millis();
        while ((button_millis() - t0) < BTN_SETTLE_MS)
        {
            __NOP();
        }
    }

    uint8_t raw = button_read_raw_pressed();

    stable_pressed = raw;
    candidate_pressed = raw;
    candidate_since = button_millis();

    btn_state = BTN_ST_IDLE;
    first_down_since = 0;
    wait_second_since = 0;

    pb_press_active = 0;
    pb_press_start = 0;
    pb_long_sent = 0;
}

// ============================================================================
// Reset state between menu and playback
// ============================================================================

void button_reset_state(void)
{
    btn_state = BTN_ST_IDLE;
    first_down_since = 0;
    wait_second_since = 0;

    pb_press_active = 0;
    pb_press_start = 0;
    pb_long_sent = 0;
}

// ============================================================================
// Menu poll: single / double / long
// ============================================================================

button_event_t button_poll(void)
{
    uint32_t now = button_millis();
    uint8_t raw = button_read_raw_pressed();

    button_event_t event = BTN_EVENT_NONE;

    // ------------------------------------------------------------------------
    // Debounce
    // ------------------------------------------------------------------------

    if (raw != candidate_pressed)
    {
        candidate_pressed = raw;
        candidate_since = now;
    }
    else if (raw != stable_pressed)
    {
        if ((now - candidate_since) >= BTN_DEBOUNCE_MS)
        {
            stable_pressed = raw;

            // ----------------------------------------------------------------
            // Stable press edge
            // ----------------------------------------------------------------
            if (stable_pressed)
            {
                if (btn_state == BTN_ST_IDLE)
                {
                    btn_state = BTN_ST_FIRST_DOWN;
                    first_down_since = now;
                }
                else if (btn_state == BTN_ST_WAIT_SECOND)
                {
                    btn_state = BTN_ST_SECOND_DOWN;
                    event = BTN_EVENT_DOUBLE;
                }
            }
            // ----------------------------------------------------------------
            // Stable release edge
            // ----------------------------------------------------------------
            else
            {
                if (btn_state == BTN_ST_FIRST_DOWN)
                {
                    btn_state = BTN_ST_WAIT_SECOND;
                    wait_second_since = now;
                }
                else if (btn_state == BTN_ST_SECOND_DOWN)
                {
                    btn_state = BTN_ST_IDLE;
                }
                else if (btn_state == BTN_ST_LONG_ACTIVE)
                {
                    btn_state = BTN_ST_IDLE;
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // Long press while first button is still held
    // ------------------------------------------------------------------------

    if (btn_state == BTN_ST_FIRST_DOWN)
    {
        if ((now - first_down_since) >= BTN_LONG_MS)
        {
            btn_state = BTN_ST_LONG_ACTIVE;
            event = BTN_EVENT_LONG;
        }
    }

    // ------------------------------------------------------------------------
    // Single click timeout
    // ------------------------------------------------------------------------

    if (btn_state == BTN_ST_WAIT_SECOND)
    {
        if ((now - wait_second_since) >= BTN_DOUBLE_MS)
        {
            btn_state = BTN_ST_IDLE;
            event = BTN_EVENT_SINGLE;
        }
    }

    return event;
}

// ============================================================================
// Playback poll: short release / long hold
// ============================================================================

button_play_event_t button_poll_playback(void)
{
    uint32_t now = button_millis();
    uint8_t raw = button_read_raw_pressed();

    button_play_event_t event = BTN_PLAY_NONE;

    // ------------------------------------------------------------------------
    // Debounce
    // ------------------------------------------------------------------------

    if (raw != candidate_pressed)
    {
        candidate_pressed = raw;
        candidate_since = now;
    }
    else if (raw != stable_pressed)
    {
        if ((now - candidate_since) >= BTN_DEBOUNCE_MS)
        {
            stable_pressed = raw;

            if (stable_pressed)
            {
                // Press start
                pb_press_active = 1;
                pb_press_start = now;
                pb_long_sent = 0;
            }
            else
            {
                // Release
                if (pb_press_active && !pb_long_sent)
                {
                    if ((now - pb_press_start) < BTN_LONG_MS)
                    {
                        event = BTN_PLAY_SHORT;
                    }
                }

                pb_press_active = 0;
            }
        }
    }

    // ------------------------------------------------------------------------
    // Long hold while pressed
    // ------------------------------------------------------------------------

    if (pb_press_active && !pb_long_sent)
    {
        if ((now - pb_press_start) >= BTN_LONG_MS)
        {
            pb_long_sent = 1;
            event = BTN_PLAY_LONG;
        }
    }

    return event;
}