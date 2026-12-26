#pragma once
/* Tags shared by the .m4a and .opus writers. All strings may be NULL or "". */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *title, *artist, *album, *genre;
    const char *comment;
    const char *source;           /* what it was recorded from: the phone, the microphone */
    const char *from;             /* how it got here: media_from_word */
    const char *url;              /* the radio station's stream */
    const char *place;            /* where, if somebody said so */
    const char *encoder;
    const char *track_id;         /* stable id: FNV-1a of the first audio */
    const char *recorded;         /* ISO-8601 local time, "" if the clock is unset */
    uint16_t    track_no, track_total;
    bool        partial;          /* joined mid-song or recovered after power loss */
    bool        stems;            /* .opus of 4 channels: two stereo streams, the music and the voice */
    const char *lyrics;           /* .opus; LRC if they are timed */
    const uint8_t *cover_jpeg;    /* front cover, may be NULL */
    size_t      cover_len;
} rec_tags_t;
