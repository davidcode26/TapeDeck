# MusicWeb

What a small music player asks the open web, and how it reads the answers: timed lyrics, album covers, radio stations, and a station's stream taken apart into sound and song titles. Four C files with no network in them: they make the address to ask and read the bytes that come back, as they come. The asking is yours.

It is part of [Tape Deck](../../README.md), which finds its lyrics, covers and stations with it, and plays radio through it, every day in its Mac and iPhone apps. **It hasn't run on a real board yet.**

| | Asks | Header |
|---|---|---|
| **Lyrics finder** | [lrclib.net](https://lrclib.net) for lyrics with times, by line or by word | [lyrics_find.h](include/musicweb/lyrics_find.h) |
| **Cover finder** | [MusicBrainz](https://musicbrainz.org) for the album, then the [Cover Art Archive](https://coverartarchive.org) for its picture | [art_find.h](include/musicweb/art_find.h) |
| **Station finder** | [radio-browser.info](https://www.radio-browser.info) for stations by name, kind of music, country or state. Also keeps your saved ones in an `.m3u` playlist | [stations.h](include/musicweb/stations.h) |
| **Radio stream reader** | nobody: it reads what a station sends | [air.h](include/musicweb/air.h) |

All four services are free and need no account or key. Each has rules for those who ask it, such as saying who you are and not asking too often: read them before you ship.

## What it does

- **Never a wrong song's lyrics.** The length has to fit within three seconds, always, and when the service was asked for songs like yours, the names have to agree too. "(feat. …)", "[Remastered]" and accents don't get in the way. Of two that fit, the one timed word by word wins. Lyrics without times are passed over.
- **Covers, the likeliest first.** Up to 12 albums, each marked with how sure it is: the same name, the same without its additions, nearly, or only like it. Yours to decide which of them may be taken without asking a person.
- **Stations you can play.** Of the directory's answers only MP3 and AAC stations are kept, each once. A name that says "93.9" gives its frequency.
- **A stream as whole frames.** `air_feed` takes the bytes in pieces of any size and calls you with each MP3 or AAC frame, ready for a decoder or a file, and with each song title sent between the sound (ICY). It reads HTTP and old Shoutcast headers, chunked answers, and `.pls` and `.m3u` playlists on the way, and says where to go when a server sends you on.
- **Nothing is believed.** Anything can come from out there, damaged or meant to harm. The tests feed the readers thousands of damaged answers.
- **Fixed memory.** No reader allocates. The lyrics finder is the large one, about 260 KB, since lyrics are long; the stream reader takes about 27 KB.

## What it isn't

- No network. It doesn't open a connection, follow a redirect or speak TLS: it tells you what to ask and where to go next.
- No decoder. Frames come out as they were sent.
- No HLS: a station cut into pieces is refused as one it can't play.

## Put it into your project

It needs two neighbours: [WebText](../webtext/README.md) for JSON and addresses, and one file of [AudioFiles](../audiofiles/README.md), `mp3_file.c`, for the MP3 frame header.

**In an ESP-IDF or PlatformIO project,** copy the three folders into `components/`. **Anywhere else,** compile `src/*.c` with `-Iinclude` and the two neighbours' `include` folders.

Finding lyrics, with your own `get` for the network:

```c
#include "musicweb/lyrics_find.h"

static lf_t f;                                             /* large: not on the stack */
lf_song_t song = { "A Song", "Its Artist", 201000 };       /* the length in ms */
char url[600];

for (int ask = 0; ask < LF_ASKS; ask++) {                  /* exactly this song, then songs like it */
    if (!lf_url(url, sizeof url, &song, ask)) continue;
    lf_begin(&f, &song, ask);
    get(url, feed, &f);                                    /* calls lf_feed(&f, bytes, n) as they arrive */
    if (lf_found(&f)) break;
}
/* lf_found(&f): the text of an .lrc file, or NULL */
```

A station's stream is in [examples/listen.c](examples/listen.c): it prints the titles and counts the sound of what `curl` fetched.

## Test

```bash
sh test/run.sh
```

It plays stations and directories that it makes up, whole and damaged, writes MP3 files of them and reads those back, and checks which lyrics and covers are taken. It asks nothing of the real services.

## License

[Apache License 2.0](../../LICENSE), like Tape Deck.
