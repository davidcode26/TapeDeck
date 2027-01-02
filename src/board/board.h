#pragma once
/*
 * Everything that differs between the supported boards. One board_*.c file is
 * active per build, picked by the TAPEDECK_BOARD_* define in boards/<board>.json.
 */
#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "esp_err.h"
#include "esp_codec_dev.h"

#if defined(TAPEDECK_BOARD_KORVO1) + defined(TAPEDECK_BOARD_WS43C) + defined(TAPEDECK_BOARD_COREBOARD1) != 1
#error "Define exactly one TAPEDECK_BOARD_* (see boards/*.json)"
#endif

#define BOARD_SD_ROOT "/sdcard"                     /* as BIGFILE_ROOT (audiofiles/bigfile.c), which is that if nothing else is said */
/* How many channels the deck's own speaker output really has: audiofiles/chan_mix makes them of what plays, as for a USB device */
#if defined(TD_AMP_MA12070P) && !defined(TAPEDECK_BOARD_COREBOARD1)
#error "TD_AMP_MA12070P: only board_coreboard1.c knows the MA12070P amplifier"
#endif
#if defined(TAPEDECK_BOARD_KORVO1) || defined(TD_ON_A_MAC) || defined(TD_AMP_MA12070P)
#define BOARD_SPK_CHANNELS 2
#else
#define BOARD_SPK_CHANNELS 1             /* the Waveshare's amplifier takes the left channel only */
#endif

typedef struct {
    uint8_t percent;            /* state of charge, 0..100 */
    bool    charging;
    bool    on_battery;         /* nothing plugged in: the battery is running the board */
    int     mv, ma;             /* now; ma positive = being used */
    int     left_mah, count;    /* left by the gauge's reckoning, and its charge counter as it is */
} board_battery_t;

const char *board_name(void);

/* 800x480 LCD + touch, with LVGL running in its own task. A board without them: board/headless.h */
esp_err_t board_display_start(void);
void      board_display_turn(bool upright);            /* from now on it is drawn upright (UI_UP_W x UI_UP_H), or again as usual. With the lock */
bool      board_display_lock(uint32_t timeout_ms);     /* 0 = wait forever */
void      board_display_unlock(void);
void      board_backlight(bool on);                    /* no-op if the board cannot switch it */
/* Holding the display lock: */
void      board_panel(bool on);                        /* the display controller itself; off, nothing is drawn. Likewise */
void      board_display_tick(bool on);                 /* the clock LVGL runs by */
/* For light sleep: */
int       board_touch_int(void);                       /* the pin that shows a touch, -1: none */
void      board_touch_sleep(bool on);
#define BOARD_SD_FILES 20        /* open at once through fopen (audiofiles/bigfile doesn't count); a tape needs 2, the rest is for whoever works beside it */
bool      board_sd_sleep(bool on);                     /* unmounts and switches off. on: false = it stays; off: false = no card any more */

esp_err_t board_sd_mount(void);                        /* at BOARD_SD_ROOT; never formats */
bool      board_sd_space(uint64_t *total, uint64_t *free_bytes);   /* false: no card */
esp_codec_dev_handle_t board_codec(void);              /* speaker and microphones, one device; NULL on failure */
void      board_codec_look(char *out, size_t n);           /* the Function-CoreBoard-1, for the console: what the codec and its amplifier are set to */
void      board_amp_off(void);                         /* until the codec is next opened */

/* Physical buttons: presses arrive through td_key(). */
void board_buttons_init(void);
bool board_has_volume_keys(void);                      /* false: the UI shows touch volume keys */

/* The board's LED. Only app/led.c asks for it, which knows whose turn it is. 0 is dark; one with a single color lights it for any other */
esp_err_t board_rec_led_init(void);
void      board_rec_led(uint32_t rgb);

/* The battery-backed clock chip, local time. False: the board has none, or it lost power. */
bool board_rtc_read(struct tm *out);
bool board_rtc_write(const struct tm *t);

/* False when the board has no fuel gauge, or no battery is connected. */
bool board_battery_read(board_battery_t *out);
