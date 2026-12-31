# AudioFiles

Reads and writes sound files on an SD card, in plain C, for a microcontroller: recordings that survive a power cut, a reader for the tags and sound of eight kinds of file, and a FLAC encoder and decoder with no library behind them.

It is part of [Tape Deck](../../README.md), whose Mac and iPhone apps use it every day. **It hasn't run on a real board yet.**

## What is in it

| | Files | |
|---|---|---|
| **Recording writers** | `wav_file`, `flac_file`, `m4a_writer`, `ogg_opus_writer`, `mp3_writer` | The sound is only ever added to. After a power cut, `…_recover` puts the rest right from what is there. WAV goes over 4 GB as RF64. M4A, Opus and MP3 take packets that are already encoded: the encoders aren't here |
| **FLAC, both ways** | `flac_file` | Encoder and decoder, 16 or 24 bits, up to 8 channels and 192 kHz. About half the size of a WAV; checked bit for bit against the real `flac` in both directions |
| **Media reader** | `media_read`, `mp3_file`, `asf_file` | Tags, cover, lyrics and length of M4A (AAC and Apple Lossless), Opus, Vorbis, MP3, WMA, FLAC, WAV and AIFF, and their sound, with jumping to any moment. FLAC, WAV and AIFF come as samples; the others as packets for a decoder, which isn't here |
| **Tag editor** | `tag_edit` | Another title and place in a finished recording, without copying the sound. A journal makes it safe against power cuts |
| **Channels and samples** | `chan_mix`, `pcm_conv` | Any number of channels to any other, each going to the speaker it is for; and any sample format to 16 bits |
| **Big files** | `bigfile` | Files over 2 GB on ESP-IDF, where `fopen` stops there: straight to FatFs, so exFAT cards take whole recordings. Elsewhere it is `fopen`. Or a source of your own, such as a file on a server (`bf_from`); `mr_open_from` reads music from it |

Each header says what its functions expect.

## How to use it

Copying a WAV or FLAC into a new FLAC with a title:

```c
media_info_t mi;
media_reader_t *in = mr_open("in.wav", &mi);                  /* tags, and what the sound is like */

const wav_fmt_t fmt = { mi.sample_rate, mi.channels, 16, false };
const rec_tags_t tags = { .title = "A title", .artist = mi.artist };
flac_writer_t *out = flac_open("out.flac", &fmt, &tags);

uint8_t *buf = malloc(MEDIA_FRAME_MAX);
size_t len;
uint32_t samples;
while (mr_read(in, buf, MEDIA_FRAME_MAX, &len, &samples) > 0) flac_write(out, buf, len);

mr_close(in);
flac_close(out, &tags);
```

[examples/to_flac.c](examples/to_flac.c) is that with its checks.

## What to expect

- **No encoders or decoders for AAC, Opus, Vorbis or MP3.** The reader hands out their packets and the writers take them; use the codec library you have.
- **The tag editor is for files these writers made**, which keep room for it.
- **On ESP-IDF the card is expected at `/sdcard`.** Compile with `-DBIGFILE_ROOT='"/elsewhere"'` if yours is mounted elsewhere, and with `-DBIGFILE_PLAIN` to use `fopen` there too.
- **One kind of file whose sound is made, not read,** can be added by the program: see `media_read_made` in [media_read.h](include/audiofiles/media_read.h). Tape Deck's soundscapes come in that way.

## Build and test

As an ESP-IDF component: copy this folder into your project's `components/`. Anywhere else it needs a C11 compiler:

```bash
cc -std=c11 -O2 -Iinclude src/*.c examples/to_flac.c -o to_flac -lm
```

Its own tests cover WAV, FLAC, the channel mixer, the M4A and Opus writers and the example. They use the real `flac` too if it is installed. The two writers are tested with macOS's own encoders and readers, and are skipped elsewhere:

```bash
sh test/run.sh
```

The tests of the MP3 writer, the media reader and the tag editor are still with [Tape Deck's tests](../../docs/DEVELOPING.md), which run this script as well.

## License

[Apache License 2.0](../../LICENSE), like Tape Deck.
