
//button.h
#ifndef BUTTON_H
#define BUTTON_H

#include <stdint.h>

typedef enum
{
    BTN_EVENT_NONE = 0,
    BTN_EVENT_SINGLE,
    BTN_EVENT_DOUBLE,
    BTN_EVENT_LONG
} button_event_t;

typedef enum
{
    BTN_PLAY_NONE = 0,
    BTN_PLAY_SHORT,
    BTN_PLAY_LONG
} button_play_event_t;

void button_init(void);

button_event_t button_poll(void);
button_play_event_t button_poll_playback(void);

void button_reset_state(void);

uint8_t button_raw_level(void);
uint8_t button_is_pressed(void);
uint32_t button_millis(void);

#endif