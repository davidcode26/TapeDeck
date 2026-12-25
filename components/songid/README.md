# SongID

The same ID for the same song on every device, worked out from what its tags say. No server hands the IDs out and no list of them is kept: two devices that have never met give a song the same ID, whatever its file is called and whatever its format. One C file.

It is part of [Tape Deck](../../README.md), whose devices share play counts, history, covers and lyrics by these IDs, every day in its Mac and iPhone apps. **It hasn't run on a real board yet.**

## What it does

- **A track ID** is a UUID of version 5 ([RFC 9562](https://www.rfc-editor.org/rfc/rfc9562)) made of the artist, the title, the album and the length rounded to 10 seconds. Any program that can make such a UUID gets the same one: the tests compare with Python's `uuid`.
- **Names are cleaned up first.** Capitals, accents, apostrophes and punctuation don't count: "Hoppípolla" by "Björk" and "HOPPIPOLLA" by "bjork" are one song. `text_plain` does that, and is useful by itself for searching while typing.
- **Another file of the same song** gets the same ID: only the length may differ a little.
- **A recording without names yet** gets its ID from when it was made.
- **A file ID** is 8 bytes made by chance, once, for one file on one device. Among a million files the chance of two alike is 1 in 37 million.
- **As text:** 36 characters, the way UUIDs are written, there and back.

## What it isn't

- **It doesn't listen.** Two files with different tags are two songs to it, and two different recordings with the same names and nearly the same length are one. Telling by the sound is what [AudioPrints](../audioprints) is for.
- **Lengths at an edge.** 2:04.9 and 2:05.1 round to different tens of seconds, so one song's two files can get two IDs. Tape Deck's library puts those together by looking at the real lengths; this file doesn't.
- **The cleaning up is fixed.** If it changed, every ID would. The tests hold some IDs that must stay.

## Put it into your project

**In an ESP-IDF or PlatformIO project,** copy the folder into `components/`. **Anywhere else,** compile `src/song_id.c` with `-Iinclude`. It brings its own SHA-1, and takes its chance from the chip on ESP-IDF and from `getentropy` elsewhere.

```c
#include "songid/song_id.h"

song_id_t id;
char text[SONG_ID_TEXT];
song_id_of(&id, "Title", "Artist", "Album", "", 241000);     /* the length in ms */
song_id_text(&id, text);                                     /* "xxxxxxxx-xxxx-5xxx-xxxx-xxxxxxxxxxxx" */
```

That as a program is [examples/id.c](examples/id.c).

## Test

```bash
sh test/run.sh
```

## License

[Apache License 2.0](../../LICENSE), like Tape Deck.
