/*
 * Says what is in a sound file, and copies a WAV or FLAC into a new FLAC with a title:    to_flac IN [OUT.flac TITLE]
 *
 * The reader gives the sound of a WAV or FLAC as 16-bit samples, whatever is in the file. The writer adds to its file
 * block by block, so what was written stays readable if the power goes.
 *
 *     cc -std=c11 -O2 -Iinclude src/[a-z]*.c examples/to_flac.c -o to_flac -lm
 */
#include <stdio.h>
#include <stdlib.h>

#include "audiofiles/flac_file.h"
#include "audiofiles/media_read.h"

static const char *const KIND[] = { "unknown", "M4A", "Opus", "MP3", "WAV", "FLAC", "made", "Apple Lossless", "Vorbis" };

int main(int argc, char **argv)
{
    if (argc != 2 && argc != 4) { fprintf(stderr, "usage: %s IN [OUT.flac TITLE]\n", argv[0]); return 2; }

    media_info_t mi;
    media_reader_t *in = mr_open(argv[1], &mi);                 /* the tags and what the sound is like, as media_probe gives them */
    if (!in) { fprintf(stderr, "%s can't be read\n", argv[1]); return 1; }
    printf("%s, %u Hz, %u channels, %u.%03u s, \"%s\" by \"%s\"%s\n", KIND[mi.fmt], (unsigned)mi.sample_rate, (unsigned)mi.channels,
           (unsigned)(mi.duration_ms / 1000), (unsigned)(mi.duration_ms % 1000), mi.title, mi.artist, mi.has_cover ? ", with a cover" : "");
    if (argc == 2) { mr_close(in); return 0; }
    if (mi.fmt != MF_WAV && mi.fmt != MF_FLAC) { fprintf(stderr, "the sound of this kind comes as packets for a decoder, not as samples\n"); mr_close(in); return 1; }

    const wav_fmt_t fmt = { mi.sample_rate, mi.channels, 16, false };
    const rec_tags_t tags = { .title = argv[3], .artist = mi.artist, .album = mi.album, .encoder = "to_flac" };
    flac_writer_t *out = flac_open(argv[2], &fmt, &tags);       /* the tags here: how much room to keep for them */
    uint8_t *buf = malloc(MEDIA_FRAME_MAX);
    size_t len;
    uint32_t samples;
    int more = out && buf ? 1 : -1;
    while (more > 0 && (more = mr_read(in, buf, MEDIA_FRAME_MAX, &len, &samples)) > 0)
        if (flac_write(out, buf, len)) more = -1;               /* the card is full, or gone */
    free(buf);
    mr_close(in);
    if (more < 0) { if (out) flac_abort(out); fprintf(stderr, "%s couldn't be written\n", argv[2]); return 1; }
    return flac_close(out, &tags) ? 1 : 0;                      /* the tags, and the length at the front */
}
