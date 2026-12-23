#pragma once
/* What the files of the Mac app share. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* sound.c: 16 bit, through CoreAudio. uid NULL: whatever the Mac uses just now */
typedef struct snd snd_t;
snd_t *snd_out(uint32_t rate, uint8_t ch, uint32_t queue_ms, const char *uid);
snd_t *snd_in(uint32_t rate, const char *uid);                                /* mono */
size_t snd_write(snd_t *s, const int16_t *pcm, size_t frames, uint32_t ms);   /* waits so long for room; frames taken */
bool   snd_read(snd_t *s, int16_t *pcm, size_t frames, uint32_t ms);          /* false: they didn't come */
void   snd_drained(snd_t *s, size_t frames, uint32_t ms);                     /* until no more than these are waiting */
void   snd_gain(snd_t *s, float db);
void   snd_close(snd_t *s);

/* devices.c: which of the Mac's inputs and outputs */
#define MAC_INPUTS 16
extern _Atomic uint32_t mac_out_picked;                 /* goes up when another output is */
bool   mac_device(bool in, char uid[128]);              /* false: none was picked, or it isn't there */
void   mac_device_dead(bool in);                       /* the one that was picked doesn't start: back to the Mac's */
int    mac_inputs(const char *name[MAC_INPUTS], int *in_use);
void   mac_input_pick(int i);
void   mac_bluetooth_settings(void);                    /* main.m: macOS's own, to connect a speaker or a headset */

long   mac_deck_zone(long otherwise);
bool   mac_zone_id(char id[40]);                       /* main.m: the Mac's time zone, if the deck knows it or one like it */

/* board.c, for the window */
#define LCD_W 800
#define LCD_H 480
typedef struct { bool on_battery; int percent; } mac_battery_t;
extern uint32_t        mac_screen[LCD_W * LCD_H];       /* as shown last */
extern _Atomic bool    mac_lit, mac_led;
void mac_touch(bool down, int x, int y);
typedef enum { TWO_DOWN, TWO_MOVE, TWO_UP, TWO_COAST, TWO_WHEEL } mac_two_t;      /* COAST: the Mac lets it run on */
void mac_key(char c);                                    /* typed on the Mac: a letter, or one of these */
enum { KEY_BACK = 8, KEY_TAB = 9, KEY_ENTER = 13, KEY_LEFT = 14, KEY_RIGHT = 15, KEY_DEL = 16, KEY_ESC = 27 };
void mac_scroll(mac_two_t what, int x, int y, float dx, float dy);
void mac_boot_button(bool held);
void mac_battery(int percent, bool plugged);            /* percent < 0: none */
bool mac_battery_get(int *percent, bool *plugged);
/* main.m, for the board */
void mac_redraw(void);
void mac_card_in_use(void);                             /* macOS has it mounted */
void mac_first_songs(void);                             /* the card is new and empty */
int  mac_card_wanted(void);                             /* the size in GB of a card that is to be formatted, once; 0: none */
bool mac_card_trash(const char *file);
/* card.c */
int  mac_card_gb(void);
bool mac_card_put(const char *from, const char *to);
extern _Atomic bool mac_card_stop;                      /* give up what is being copied */
/* drop.m: songs dropped on the window */
extern _Atomic bool mac_ready;                          /* the deck has started, card and all */
void mac_drop_end(void);
#ifdef __OBJC__
@class NSPasteboard;
bool mac_drop(NSPasteboard *p);                         /* false: no files */
#endif
