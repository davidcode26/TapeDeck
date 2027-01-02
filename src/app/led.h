#pragma once
/*
 * The board's LED, and who has it. Everybody only says what they would like to show; the first of this list that wants something has it, and
 * when that one is done, the next. Dark is something to show, too: the dark half of a blink isn't free for the others.
 * A board whose LED has one color lights it for any.
 */
#include <stdint.h>

typedef enum {
    LED_FLASHES,                                /* a few white flashes: something has happened (led_flash) */
    LED_REC,                                    /* the deck's REC lamp: red, or blue while Bluetooth is waited for */
    LED_STICK,                                  /* there is no memory stick: a slow blink */
    LED_DISK,                                   /* the memory stick is read or written to */
    LED_WHOS
} led_who_t;

#define LED_FREE     -1                         /* wants nothing */
#define LED_DARK     0x000000
#define LED_RED      0x400000                   /* red alone: with a little green and blue in it, it looked pink */
#define LED_BLUE     0x041040                   /* as dim as the red */
#define LED_WHITE    0x404040
#define LED_DIM_RED  0x0D0000                   /* 5 % */
#define LED_DIM_GREEN 0x000D00

void led_init(void);
void led_want(led_who_t who, int32_t rgb);      /* any task. Cheap to call again and again: only changes are sent */
void led_flash(int ms);                         /* white, five times, each so long */
void led_stick(void);                           /* 4 times a second: blinks for a stick that isn't there, on the boards that have one */
