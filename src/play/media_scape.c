#include "play/media_scape.h"

#include <stdio.h>
#include <stdlib.h>

#include "soundscapes/scape.h"
#include "audiofiles/media_read.h"

/* the text of a soundscape: what to make */
static bool text_of(bf_t *f, scape_t *sc)
{
    char *t = malloc(SCAPE_TEXT);
    const size_t n = t ? bf_read(f, t, SCAPE_TEXT) : 0;
    const bool ok = n && scape_parse(t, n, sc);
    free(t);
    return ok;
}

/* and what the library says about it */
static int info_of(bf_t *f, scape_t *sc, media_info_t *mi)
{
    if (!text_of(f, sc)) return -1;
    mi->sample_rate = SCAPE_RATE;
    mi->channels = 2;
    mi->duration_ms = sc->seconds * 1000;
    mi->total_samples = (uint64_t)sc->seconds * SCAPE_RATE;
    snprintf(mi->title, sizeof mi->title, "%s", sc->title);
    snprintf(mi->artist, sizeof mi->artist, "Soundscapes");
    snprintf(mi->album, sizeof mi->album, "Soundscapes");
    mi->from = FROM_SCAPE;
    mi->has_cover = true;                               /* painted when it is asked for */
    return 0;
}

static int      info(bf_t *f, media_info_t *mi) { scape_t sc; return info_of(f, &sc, mi); }
static bool     cover(bf_t *f, uint8_t **jpeg, size_t *len) { scape_t sc; return text_of(f, &sc) && scape_cover(&sc, jpeg, len); }
static void    *open_it(bf_t *f, media_info_t *mi) { scape_t sc; return info_of(f, &sc, mi) ? NULL : scape_open(&sc); }
static size_t   read_it(void *p, int16_t *pcm, size_t frames) { return scape_read(p, pcm, frames); }
static uint64_t pos(void *p) { return scape_pos(p); }
static void     seek(void *p, uint32_t ms) { scape_seek(p, ms); }
static void     close_it(void *p) { scape_close(p); }

static const media_made_t s_scapes = { ".scape", SURF_BLOCK, info, cover, open_it, read_it, pos, seek, close_it };

void media_scape_init(void) { media_read_made(&s_scapes); }
/* programs that never get to main.c, such as the tests, have it by linking this file */
__attribute__((constructor)) static void at_start(void) { media_scape_init(); }
