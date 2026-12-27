#pragma once
/* What the files of the iPhone app share. */
#include <stdbool.h>
extern char ios_docs[512];                              /* the folder that the Finder and the Files app show */
void ios_scan_soon(void);                               /* files.m: somebody may have put songs there */
void ios_files_start(void);
extern bool ios_new;                                    /* started for the first time */
void ios_devices_start(void);                           /* devices.m: headphones pulled out, calls */
void ios_volume(float v);                               /* main.m: the phone's own, 0..1 */
#define IOS_PATH 1100
void ios_real_path(char *out, const char *path);        /* card.c: where a file of the card's really is. out: IOS_PATH */
#ifdef __OBJC__
@class NSURL, NSArray;
void ios_import_folder(NSURL *u);                       /* import.m: takes in a folder of songs */
void ios_open(NSArray *urls);                           /* share.m: files other apps give us */
#endif
void ios_sent_look(void);                               /* sent.m: what other apps' Share lists left for us */
void ios_start(void);                                    /* main.m: the deck, if it isn't running. Without a screen, too */
void ios_play_soon(void);                                /* voice.m: on with what was heard last */
void ios_route_picker(void);                            /* iOS's list of speakers */
void ios_import_start(void);                            /* import.m: a folder of songs from the Files app; one that wasn't done goes on */
void ios_deck_start(void);                              /* main.m: the deck, if it doesn't run yet */
void ios_scan_now(void);                                /* files.m: the deck looks through its library now, not once the folder is quiet */
uint64_t ios_room(void);                               /* import.m: the free room as iOS counts it; 0: unknown */
void ios_import_later(void);                            /* the app leaves the screen: what is left of it, and the AudioPrints, when iOS has time at night */
void ios_import_pick(void);                             /* the button: which folder. While one is taken in, it stops that */
void ios_nearby_start(void);              /* nearby.m: what the app hears in the room, on the lock screen. Main thread, once the deck has started */
