#pragma once
/*
 * The model that hears what a song sounds like (songparts/songparts.h, songparts_model_t). Only the apps have one (TD_HEARING, mac/hearing.m), and only
 * if they were built with it: it is 70 MB, and not in the project's repository: components/songparts/tools/make_model.py makes it. A board gets what they found (lib/sounds.h).
 */
#include "songparts/songparts.h"

#ifdef TD_HEARING
bool hearing_there(void);                                    /* there is one, whether it may work now or not. Any task */
bool hearing_may(void);                                      /* there is one, and one song won't hurt: not hot, not saving power. Any task */
bool hearing_ready(void);                                    /* there is one, and it may work for hours: plugged in, too. Any task */
const songparts_model_t *hearing_open(void);                 /* takes some seconds the first time. NULL: it can't be had. For one task */
void hearing_close(void);                                    /* gives its memory back; when nobody hears any more */
int hearing_at_once(void);                                   /* so many songs at a time are fastest. The model's hear may be called from as many tasks */
#define HEARING_MOST 6
#else
static inline bool hearing_there(void) { return false; }
static inline bool hearing_may(void) { return false; }
static inline bool hearing_ready(void) { return false; }
static inline const songparts_model_t *hearing_open(void) { return NULL; }
static inline void hearing_close(void) { }
static inline int hearing_at_once(void) { return 1; }
#define HEARING_MOST 1
#endif
