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
#define SND_AHEAD_MS 80
#define SND_KEEP_MS 200                                 /* in store while a song plays */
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
bool   mac_zone_id(char id[40]);                       /* zone.m: the Mac's time zone, if the deck knows it or one like it */
void   mac_zone_start(void);                           /* first of all */
void   mac_zone_look(void);                            /* the system's may have changed: on the main thread, once the deck runs */

void   mac_remote_start(void);                         /* remote.m: Now Playing, media keys, buttons on headphones */
void   mac_remote_press(int key);                      /* a td_key_t, for scripts */

/* board.c, for the window */
#include "ui/ui_width.h"
#define LCD_W UI_W
#define LCD_H 480
#ifdef TD_ANY_WIDTH                                     /* the iPhone app */
#define LCD_MOST 1040
#else
#define LCD_MOST 800
#endif
typedef struct { bool on_battery; int percent; } mac_battery_t;
extern uint32_t        mac_screen[LCD_MOST * LCD_H];       /* as shown last */
extern _Atomic bool    mac_lit, mac_led;
void mac_touch(bool down, int x, int y);
void mac_touch_lost(void);                              /* the finger was the phone's: nothing is pressed */
typedef enum { TWO_DOWN, TWO_MOVE, TWO_UP, TWO_COAST, TWO_WHEEL } mac_two_t;      /* COAST: the Mac lets it run on */
void mac_key(char c);                                    /* typed on the Mac: a letter, or one of these */
enum { KEY_BACK = 8, KEY_TAB = 9, KEY_ENTER = 13, KEY_LEFT = 14, KEY_RIGHT = 15, KEY_DEL = 16, KEY_ESC = 27 };
void mac_scroll(mac_two_t what, int x, int y, float dx, float dy);
void mac_boot_button(bool held);
void mac_battery(int percent, bool plugged);            /* percent < 0: none */
bool mac_battery_get(int *percent, bool *plugged);
/* main.m, for the board */
void mac_redraw(void);
void mac_project_page(void);                             /* in the browser */
void mac_card_in_use(void);                             /* macOS has it mounted */
void mac_first_songs(void);                             /* the card is new and empty */
bool mac_card_trash(const char *file);
/* what the menu has asked for before the app started itself anew. FORMAT, OUT and IN are done once; LIVE stays */
typedef enum { CARD_FILE, CARD_FORMAT, CARD_OUT, CARD_IN, CARD_LIVE, CARD_ERASE, CARD_FOLDER, CARD_FILL } mac_job_t;
mac_job_t mac_card_job(int *gb);                        /* gb, to erase a drive: up to 32 means FAT32, over that exFAT */
int  mac_card_drive(mac_job_t j, uint64_t *size, uint32_t *sector);           /* the drive it is about, open; asks the user what it must. -1: not to be had */
/* folder.m */
bool mac_folder_path(char *o, size_t cap, bool next);   /* the folder in use; next: the one a card is to be copied into */
bool mac_folder_keep(void);                             /* that one is in use from now on */
bool mac_folder_kept(void);
bool mac_folder_again(const char *dir);                 /* it can't be opened: true, try once more, maybe with another one */
void mac_folder_watch(const char *dir);                 /* the library looks again when files have come or gone */
void mac_card_erased(void);                             /* the drive in use: its marks are others now */
void mac_card_no_drive(void);                           /* from now on the file again */
void mac_tell(const char *what, const char *more);      /* and waits until it is read */
void mac_progress(const char *what, double part);       /* < 0: over */
uint64_t mac_room(void);                                /* on the disk with the card's file */
/* drive.c: real drives and cards, through drive/service.c */
typedef struct { char bsd[32], name[128], uuid[64]; uint64_t size; bool fits; } mac_drive_t;      /* fits: FAT32 or exFAT */
int  mac_drives(mac_drive_t *out, int cap);
int  mac_drive_open(const char *bsd, uint64_t *size, uint32_t *sector, char error[16]);          /* gone, busy, cancelled, blocked, other */
bool mac_drive_flush(void);
void mac_drive_close(void);                             /* macOS mounts it again */
void mac_drive_gone(void);                              /* main.m: it was pulled out while the deck used it */
/* card.c */
int  mac_card_gb(void);
bool mac_card_put(const char *from, const char *to);
bool mac_card_folder(void);                             /* it works in a folder of the Mac, see folder.c */
bool mac_card_live(void);                               /* the deck works on a real drive */
void mac_card_gone(void);
void mac_card_end(void);                                /* the app quits */
extern _Atomic bool mac_card_stop;                      /* give up what is being copied */
/* drop.m: songs dropped on the window */
extern _Atomic bool mac_ready;                          /* the deck has started, card and all */
void mac_drop_end(void);
#ifdef __OBJC__
@class NSPasteboard;
bool mac_drop(NSPasteboard *p);                         /* false: no files */
#endif
