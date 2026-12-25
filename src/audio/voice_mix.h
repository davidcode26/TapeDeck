#pragma once
/*
 * Karaoke's mixer: 10 ms of music, a voice on top, down to the board's one speaker. A USB microphone's
 * clock is never quite the codec's, so its sound waits in a short queue that is read a hair faster or
 * slower to stay about 25 ms long. Portable C; one thread mixes, another may push USB sound.
 */
#include "audiofiles/wav_file.h"

#define VM_STEP      480                    /* frames at 48 kHz */
#define UA_MAX_FRAME (32 * 4)

typedef struct vm vm_t;
vm_t *vm_create(void);
void  vm_destroy(vm_t *v);
void  vm_reset(vm_t *v);                             /* before each run: silence in the room */
/* music: stereo, in place, both channels the same afterwards. board: the on-board microphones' 10 ms, or NULL. */
void  vm_mix(vm_t *v, int16_t *music, const int16_t *board, uint8_t level, bool echo);

bool  vm_usb_open(vm_t *v, const wav_fmt_t *f);      /* false: no memory, or not a rate it can bring to 48 kHz */
void  vm_usb_push(vm_t *v, const void *raw);         /* 10 ms as usb_mic_read_raw gives it */
bool  vm_usb_wanted(vm_t *v);
void  vm_usb_gone(vm_t *v);                          /* the reader has let go: nothing more comes */
void  vm_usb_close(vm_t *v);                         /* waits for that */
