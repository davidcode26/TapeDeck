#pragma once
/* What the files of the Android app share. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <jni.h>

extern char and_docs[512];                              /* the folder with the songs (card.c) */

/* zone.c. name: as Android calls the time zone; min: what it is ahead of Greenwich on each of the next ZONE_DAYS days from t on, minutes */
#define ZONE_DAYS 366
void and_zone_start(const char *name, const int *min, int64_t t);       /* first of all */
void and_zone_look(const char *name, const int *min, int64_t t);        /* it may have changed: once the deck runs */

JNIEnv *and_java(void);                                 /* screen.c: for calls into Java, on any thread */
void and_remote_load(JNIEnv *e);                        /* remote.c: finds its half in Java, on the thread that loads the library */
void and_remote_start(void);
/* card.c: the phone's own Music folder, to play from as it is. NULL: not (any more) */
void and_music(const char *dir);
bool and_has_music(void);
/* the network. ../mac/net.c has the deck's Wi-Fi, tls.c what only Java can do */
void and_tls_load(JNIEnv *e);
void and_net_watch(void);                               /* from now on and_net_changed is called */
void and_net_changed(bool internet);                    /* net.c: the phone's network is another one. false: none is left */
void and_net_close(int fd);                             /* net.c: a socket of chip_socket's */
bool and_importing(void);
void and_take_load(JNIEnv *e);                          /* take.c: likewise */
float and_heat(bool *light);                            /* screen.c: how near the phone is to slowing down much, 1: there. NAN: it doesn't say. light: it slows down a little */
void and_mic_may(bool yes);                             /* sound.c: what the user said to Android about the microphone */
void and_call(const char *name, int v);                 /* screen.c: Deck.java's function of that name */
