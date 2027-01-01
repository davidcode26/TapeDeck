#pragma once
/*
 * The workbench's list of background jobs: WAV recordings to Opus or FLAC, effects or the
 * speech filter on a song, a karaoke copy of it (render_vocals),
 * and deleting copies of one; and deleting songs, and tapes with theirs.
 *
 * One task of the lowest priority works through it. The list belongs to that task: the functions here
 * put a message in its queue and return, and jobs_list hands out a copy. It works while the deck plays and
 * records, with what the processor has left, and waits only while the card is busy (app/disk.h).
 * With nothing on the list it makes the slices of the songs (work/slicer.h), listens to them (work/listener.h), and looks for copies (work/twins.h).
 *
 * Nothing is lost by a power cut: the list is on the card, output is written to /TapeDeck/.jobs and
 * moved next to its source only when complete, and a source is deleted last of all.
 */
#include "soundkit/effects.h"
#include "lib/library.h"
#include "work/render.h"
#include <stdbool.h>
#include <stdint.h>

#define JOBS_MAX 64

typedef enum { JOB_CONVERT, JOB_EFFECTS, JOB_DOUBLE, JOB_SPEECH, JOB_LABEL, JOB_DELETE, JOB_VOCALS } job_kind_t;   /* DOUBLE: src goes, dst takes its place in the playlists */
typedef enum { JOB_WAITING, JOB_RUNNING, JOB_DONE, JOB_FAILED, JOB_GONE } job_state_t;    /* GONE: only in events */
typedef enum { HOLD_NO, HOLD_PAUSED, HOLD_PLAYBACK } job_hold_t;     /* PLAYBACK: the file is being played */

typedef struct {
    uint32_t    id;                         /* given by the list */
    uint8_t     kind, state, error;         /* error: rn_result_t */
    bool        delete_source;              /* CONVERT: once the copy has been checked */
    bool        source_deleted;
    uint8_t     to;                         /* rn_to_t; CONVERT: not WAV */
    uint16_t    kbps;
    uint16_t    permille;
    fx_params_t fx;
    char        src[LIB_PATH_MAX], dst[LIB_PATH_MAX];         /* dst: "" until the copy is complete; DOUBLE: the one to keep; LABEL: the title, a 0, the place;
                                             * DELETE: "", or the name of the tape whose list src is */
} job_t;

bool     jobs_init(void);
bool     jobs_add(const job_t *j);          /* kind, src and the options. false: no memory, or the queue is full */
/* Another title and place for one of our recordings. The library has them at once; the file as soon as nobody plays it
 * and nothing is recorded, before any other job and even when the list is paused. */
bool     jobs_label(const char *path, const char *title, const char *place);
/* A song goes: off the library at once, then the file and its place on every tape, as soon as nobody plays it and nothing is
 * recorded; also when the list is paused. Taken off the list before that, it comes back. */
bool     jobs_delete(const char *path);
/* A tape and all its songs. The tape is gone when this returns. */
bool     jobs_delete_tape(const char *name);
void     jobs_cancel(uint32_t id);          /* takes it off the list, in whatever state; files that exist stay */
void     jobs_retry(uint32_t id);
void     jobs_clear_done(void);
void     jobs_pause(bool on);
bool     jobs_paused(void);
bool     jobs_busy(void);                  /* one is running, or will as soon as it may; labels and deleting don't count, they can wait for ever */
job_hold_t jobs_hold(void);                 /* why nothing moves just now */
uint32_t jobs_list(job_t *out, uint32_t cap);   /* oldest first; returns how many */
