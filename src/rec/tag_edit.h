#pragma once
/*
 * Gives a finished recording of ours another title and place, in the file's own tags. The sound isn't touched
 * and nothing is copied: only the part with the tags is written again (.opus and .flac have room kept in it,
 * .mp3 too, .m4a and .wav have it at the end).
 *
 * A power cut can't break the recording. What is about to be written goes into a journal on the card first;
 * tag_edit_resume() at the next start finishes the job from there. Portable C, host-tested.
 */
#include <stdbool.h>

#define TE_NAME  128        /* sizes with the 0 */
#define TE_PLACE 64

typedef enum {
    TE_OK,
    TE_BUSY,                /* somebody has the file open: later */
    TE_NOT_OURS,            /* not a recording of this deck, or no room for the tags */
    TE_ERROR,               /* the card */
} te_result_t;

/* title: not empty. place: "" takes it away. */
te_result_t tag_edit(const char *path, const char *journal, const char *title, const char *place);
void        tag_edit_resume(const char *journal);
