/* For tests: the files the library keeps its songs in, beside the index path a test gives it; and index.bin as it was written
 * before there was a table, to see that one is still taken over. */
#ifndef TD_TEST_SONGS_FILES_H
#define TD_TEST_SONGS_FILES_H
#include "lib/library.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

/* Tables/<name> beside idx */
static inline const char *songs_file(const char *idx, const char *name, char *out, size_t cap)
{
    const char *slash = strrchr(idx, '/');
    snprintf(out, cap, "%.*sTables/%s", slash ? (int)(slash + 1 - idx) : 0, idx, name);
    return out;
}
/* as if the library had never seen its songs */
static inline void songs_forget(const char *idx)
{
    char p[700];
    remove(songs_file(idx, "songs.tbl", p, sizeof p));
    remove(songs_file(idx, "songs.notes", p, sizeof p));
    remove(idx);
}

/* version 5: as it was last; 4: without the IDs; 3: without where a song is from, too */
typedef struct { FILE *f; int version; } old_index_t;
static inline bool old_index_begin(old_index_t *o, const char *path, int version)
{
    const uint32_t hdr[2] = { 0x584C4454u, (uint32_t)version };
    o->version = version;
    return (o->f = fopen(path, "wb")) && fwrite(hdr, 1, sizeof hdr, o->f) == sizeof hdr;
}
static inline void old_index_str(old_index_t *o, const char *s) { const uint8_t l = (uint8_t)strlen(s); fputc(l, o->f); fwrite(s, 1, l, o->f); }
/* t NULL: a song that was removed. track: 16 bytes */
static inline void old_index_song(old_index_t *o, const lib_track_t *t, const void *track, uint64_t file, uint32_t origin)
{
    if (!t) { fputc(0, o->f); return; }
    const uint8_t flags = (uint8_t)((t->has_art ? 1 : 0) | (t->partial ? 2 : 0) | (t->ours ? 8 : 0)), from = (uint8_t)t->from, channels = (uint8_t)t->channels, format = (uint8_t)t->format;
    const uint64_t size = t->size;
    const int64_t mtime = t->mtime;
    const uint32_t ms = t->duration_ms, rate = t->sample_rate;
    const uint16_t no = (uint16_t)t->track_no, total = (uint16_t)t->track_total;
    fputc(1, o->f);
    fwrite(&size, 1, 8, o->f); fwrite(&mtime, 1, 8, o->f); fwrite(&ms, 1, 4, o->f); fwrite(&rate, 1, 4, o->f); fwrite(&no, 1, 2, o->f); fwrite(&total, 1, 2, o->f);
    fputc(channels, o->f); fputc(format, o->f); fputc(flags, o->f);
    if (o->version > 3) fputc(from, o->f);
    if (o->version > 4) { fwrite(track, 1, 16, o->f); fwrite(&file, 1, 8, o->f); fwrite(&origin, 1, 4, o->f); }
    old_index_str(o, t->path); old_index_str(o, t->title); old_index_str(o, t->artist); old_index_str(o, t->album); old_index_str(o, t->genre); old_index_str(o, t->place);
}
static inline bool old_index_end(old_index_t *o) { return fclose(o->f) == 0; }
#endif
