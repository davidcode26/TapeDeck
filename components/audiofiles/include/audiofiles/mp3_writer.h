#pragma once
/*
 * MP3 files out of frames that are MP3 already: from a radio station, nothing is encoded. In front of them go an ID3v2.4
 * tag with room to change it later, and a frame of silence that says how long the file is, so that players show
 * the time and find their way in it ("Info" / "Xing"). Portable C.
 *
 * Every frame stands for itself, so after a power cut everything up to the last mp3w_sync is there; mp3w_recover
 * puts the length and the tags in.
 */
#include "audiofiles/rec_tags.h"

#define MP3W_TAG  4096                       /* bytes of the tag, always */
#define MP3W_MAX  (1024u * 1024 * 1024)      /* readers count with 31 bits: go on in another file by then. 7 h at 320 kbit/s */

typedef struct mp3_writer mp3_writer_t;

mp3_writer_t *mp3w_open(const char *path);
int      mp3w_frame(mp3_writer_t *w, const uint8_t *frame, size_t len);      /* one whole frame, its header in front */
int      mp3w_sync(mp3_writer_t *w);
uint32_t mp3w_duration_ms(const mp3_writer_t *w);
uint64_t mp3w_bytes(const mp3_writer_t *w);
int      mp3w_close(mp3_writer_t *w, const rec_tags_t *tags);                 /* frees w */
void     mp3w_abort(mp3_writer_t *w);                                        /* deletes the file */
int      mp3w_recover(const char *path, const rec_tags_t *tags, uint32_t *duration_ms);

/* for tag_edit: the same tag (MP3W_TAG bytes) with another title and place; false: it isn't one of these */
bool     mp3w_retag(uint8_t *tag, const char *title, const char *place);
