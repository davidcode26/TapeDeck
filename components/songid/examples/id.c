/*
 * The ID of a song, from what its tags say:
 *
 *     ./id "Title" "Artist" "Album" 241        (the length in seconds)
 *
 * The same four give the same ID on every device, however the names are written.
 */
#include "songid/song_id.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc != 5) { fprintf(stderr, "use: id TITLE ARTIST ALBUM SECONDS\n"); return 1; }
    song_id_t id;
    char text[SONG_ID_TEXT];
    song_id_of(&id, argv[1], argv[2], argv[3], "", (uint32_t)strtoul(argv[4], NULL, 10) * 1000);
    song_id_text(&id, text);
    puts(text);
    return 0;
}
