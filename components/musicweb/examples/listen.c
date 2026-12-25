/*
 * What a radio station sends, taken apart: reads a station's raw answer from stdin and prints its song titles and how much
 * sound came with them. Nothing is played, and nothing is asked: curl does the asking.
 *
 *     curl -s --raw -i -H "Icy-MetaData: 1" --max-time 20 http://a-station.example/stream | ./listen
 */
#include "musicweb/air.h"
#include <stdio.h>

static unsigned s_frames;
static void frame(void *ctx, const air_fmt_t *f, const uint8_t *data, size_t len) { (void)ctx; (void)f; (void)data; (void)len; s_frames++; }
static void title(void *ctx, const char *raw)
{
    (void)ctx;
    char artist[AIR_TEXT], song[AIR_TEXT];
    if (air_song(raw, artist, song, sizeof artist)) printf("%s: %s\n", artist[0] ? artist : "?", song);
}

int main(void)
{
    static air_t a;
    static uint8_t buf[4096];
    air_begin(&a, "http://station/", &(air_to_t){ .frame = frame, .title = title });
    air_result_t rc = AIR_OK;
    for (size_t n; rc == AIR_OK && (n = fread(buf, 1, sizeof buf, stdin)) > 0;) rc = air_feed(&a, buf, n);
    if (rc == AIR_OK) rc = air_end(&a);
    if (rc == AIR_GO_TO) { printf("it is somewhere else: %s\n", a.url); return 0; }
    if (rc != AIR_OK) { fprintf(stderr, "%s\n", rc == AIR_REFUSED ? "the station refused" : "neither MP3 nor AAC"); return 1; }
    const double s = a.fmt.rate ? (double)s_frames * a.fmt.samples / a.fmt.rate : 0;
    printf("%s, %u Hz, %u channels: %u frames, %.1f s\n", a.fmt.codec == AIR_AAC ? "AAC" : "MP3", (unsigned)a.fmt.rate, (unsigned)a.fmt.ch, s_frames, s);
    return 0;
}
