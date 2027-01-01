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
bool and_importing(void);
void and_take_load(JNIEnv *e);                          /* take.c: likewise */
void and_call(const char *name, int v);                 /* screen.c: Deck.java's function of that name */
