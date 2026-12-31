#pragma once
/* What the files of the Mac app share. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifndef MAC_NAME
#define MAC_NAME "the Mac"
#endif

/* sound.c: 16 bit, through CoreAudio. uid NULL: whatever the Mac uses just now */
typedef struct snd snd_t;
#define SND_QUEUE_MS 60                                 /* of the deck's speaker, and what CoreAudio has of it besides */
#ifdef TD_PLAIN_FILES                                   /* the iPhone: with Bluetooth headphones it fetches in bursts, and 20 ms in store weren't enough */
/* With the screen off iOS fetches some 90 ms at once, to wake the iPhone up less often. Twice that is with CoreAudio then: with 80 ms
 * there each fetch came up short, and the sound was chopped */
#define SND_AHEAD_MS 200
#define SND_KEEP_MS 100                                 /* in store while a song plays */
#else
#define SND_AHEAD_MS 40
#define SND_KEEP_MS 10
#endif
#define SND_STAY_MS 30                                  /* so much isn't taken back when another song comes */
snd_t *snd_out(uint32_t rate, uint8_t ch, uint32_t queue_ms, const char *uid);
snd_t *snd_in(uint32_t rate, const char *uid);                                /* mono */
size_t snd_write(snd_t *s, const int16_t *pcm, size_t frames, uint32_t ms);   /* waits so long for room; frames taken */
bool   snd_read(snd_t *s, int16_t *pcm, size_t frames, uint32_t ms);          /* false: they didn't come */
void   snd_drained(snd_t *s, size_t frames, uint32_t ms);                     /* until no more than these are waiting */
void   snd_gain(snd_t *s, float db);
void   snd_close(snd_t *s);
extern _Atomic int mac_mics;                            /* inputs that are open */

/* devices.c: which of the Mac's inputs and outputs */
#define MAC_INPUTS 16
extern _Atomic uint32_t mac_out_picked, mac_in_picked;  /* goes up when another output, or input, is */
bool   mac_device(bool in, char uid[128]);              /* false: none was picked, or it isn't there */
void   mac_device_dead(bool in);                       /* the one that was picked doesn't start: back to the Mac's */
int    mac_inputs(const char *name[MAC_INPUTS], int *in_use);
void   mac_input_pick(int i);
typedef enum { MAC_BUILT_IN, MAC_USB, MAC_BLUETOOTH } mac_link_t;
mac_link_t mac_link(bool in, int i);                    /* how one of those listed last is connected */
void   mac_bluetooth_settings(void);                    /* main.m: macOS's own, to connect a speaker or a headset */

long   mac_deck_zone(long otherwise);
bool   mac_zone_id(char id[40]);                       /* zone.c: the Mac's time zone, if the deck knows it or one like it */
extern long mac_zone;                                  /* s east of Greenwich */
void   mac_zone_is(const char *id);                    /* zone.m, or ../android/zone.c, has found out; NULL: none the deck knows */
void   mac_zone_told(void);                            /* and the deck runs: it goes by it if it is another than the last time */
void   mac_zone_start(void);                           /* first of all */
void   mac_zone_look(void);                            /* the system's may have changed: on the main thread, once the deck runs */

void   ios_nearby_start(void);                         /* ../ios/nearby.m: what is heard in the room, in the menu bar; only with TD_NEARBY. Main thread */
void   ios_nearby_quit(void);
void   ios_nearby_click(void);                         /* for scripts: on the song's title in the menu bar */
void   mac_remote_start(void);                         /* remote.m: Now Playing, media keys, buttons on headphones */
void   mac_remote_press(int key);                      /* a td_key_t, for scripts */

/* board.c, for the window */
#include "ui/ui_width.h"
extern _Atomic bool    mac_up;                          /* what mac_screen has is upright */
#define LCD_W (mac_up ? UI_UP_W : UI_W)
#define LCD_H (mac_up ? UI_UP_H : 480)
#ifdef TD_ANY_WIDTH                                     /* the iPhone app */
#define LCD_MOST 1040
#else
#define LCD_MOST 800
#endif
extern uint32_t        mac_screen[LCD_MOST * 480];       /* as shown last */
extern _Atomic bool    mac_lit, mac_led;
void mac_touch(bool down, int x, int y);
void mac_touch_lost(void);                              /* the finger was the phone's: nothing is pressed */
typedef enum { TWO_DOWN, TWO_MOVE, TWO_UP, TWO_COAST, TWO_WHEEL } mac_two_t;      /* COAST: the Mac lets it run on */
void mac_key(uint32_t c);                                  /* typed on the Mac or on the phone's own keyboard: a letter, or one of these */
void mac_frame(void);                                   /* the display is about to show the next picture: 60 times a second */
void ios_keys(int want);                                /* ios/main.m: OWN_...; 0: nothing is typed into now */
enum { OWN_KEYS = 1, OWN_SECRET = 2, OWN_CAPITAL = 4 };
enum { KEY_BACK = 8, KEY_TAB = 9, KEY_ENTER = 13, KEY_LEFT = 14, KEY_RIGHT = 15, KEY_DEL = 16, KEY_ESC = 27 };
void mac_scroll(mac_two_t what, int x, int y, float dx, float dy);
void mac_boot_button(bool held);
void mac_battery(int percent, bool plugged);            /* for scripts: pretends to have this one. percent < 0: none */
/* main.m, for the board */
void mac_redraw(void);
void mac_turned(void);                                  /* mac_up has changed */
void mac_guide_page(void);                               /* how to use it, in the browser */
void mac_project_page(void);                             /* in the browser */
void mac_card_in_use(void);                             /* another Tape Deck has the folder */
void mac_first_songs(void);                             /* the folder is new and empty */
void mac_again(void);                                   /* starts the app anew */
/* folder.m */
extern bool mac_scripted;                               /* questions answer themselves */
extern bool mac_home_given;                             /* the app keeps everything in a folder named as it was started */
extern _Atomic int mac_answer;                          /* with this button; -1: the last one */
void mac_pick_folder(void);
void mac_show_folder(void);
bool mac_folder_path(char *o, size_t cap, bool *fresh); /* the folder in use; fresh: it was made just now */
bool mac_folder_again(const char *dir);                 /* it can't be opened: true, try once more, maybe with another one */
void mac_folder_watch(const char *dir);                 /* the library looks again when files have come or gone */
/* card.c */
bool mac_card_put(const char *from, const char *to);
extern _Atomic bool mac_card_stop;                      /* give up what is being copied */
/* drop.m: songs dropped on the window */
extern _Atomic bool mac_ready;                          /* the deck has started, card and all */
void mac_drop_end(void);
#ifdef __OBJC__
@class NSPasteboard;
bool mac_drop(NSPasteboard *p);                         /* false: no files */
#endif
