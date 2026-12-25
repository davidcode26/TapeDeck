# AudioPrints

Knows a recording by its sound. It tells which song of your own library is playing in the room, and which files are the same recording, with no internet and no service. Plain C, made for a microcontroller (the ESP32-S31), and it runs the same on a Mac or an iPhone.

It is part of [Tape Deck](../../README.md), which uses it every day in its Mac and iPhone apps. **It hasn't run on a real board yet**, and it has been tried with pretended rooms and speakers, not yet with a real microphone.

| | |
|---|---|
| A song's print | 18 bytes for each 0.48 s: about 9 KB for 4 minutes |
| A rough print, to pick the few songs worth comparing | 3 bytes for each 0.96 s: about 750 bytes a song |
| Memory while listening | about 40 KB for the tones and 45 KB for the search |
| Sound in | 16-bit samples, 8 to 192 kHz, any number of channels |
| Needs | a C11 compiler and `libm`. No tables in the flash, single precision only |

## What it is made of

- **`tones.h`** turns sound into 36 tones an octave, whatever the octave, 8 times a second. No scale and no exact tuning is assumed.
- **`print.h`** packs those into a print, finds the song that is heard among any number of prints, follows it once it is found, and tells whether two files are the same recording.
- **`rough.h`** makes the small prints that show which songs of a large library are worth reading from the card at all. By itself it names none.

Where the prints are kept is up to you: the search asks for them through a function you give it. Tape Deck keeps them in one file on its card (`src/lib/prints`, `src/lib/roughs`) and decides when to listen in `src/audio/ear`.

## How to use it

A print of each song, made once:

```c
static void to_print(void *arg, uint32_t n, const float v[TONES])
{
    if (n % TONES_STEP == 0) print_pack(v, my_print + n / TONES_STEP * PRINT_STEP);
}

tones_t *t = tones_create(44100, 2, to_print, NULL);
tones_feed(t, pcm, frames);                 /* as often as you like */
tones_destroy(t);
```

Then the search, while the microphone listens:

```c
print_find_t *f = print_find_create();
print_find_start(f);
/* for every value that tones gives for the microphone: */
print_find_heard(f, v);
/* now and then, once 4.8 s were heard: */
if (print_find_part(f, read_steps, NULL)) {
    /* the first time, give it every song, in as many pieces as you read them in */
    print_find_song(f, id);
    print_find_look(f, steps, n);
    print_find_all(f);
    /* then ask */
    print_hit_t hit;
    if (print_find_answer(f, &hit, read_steps, NULL, NULL)) { /* hit.song, and hit.at: where in it */ }
}
```

[examples/which_song.c](examples/which_song.c) is all of that as a small program for WAV files. `print.h` explains the rest: following a song through talk (`print_go`), refrains that come twice (`print_find_places`), and copies of one recording (`print_same`, `print_alike`).

## What to expect

- **It would rather say nothing than something wrong.** There is no answer before every song had its turn, and none unless one song is clearly ahead of all unrelated ones.
- **Nothing has a deadline.** A slow card gets through fewer songs between two blocks of sound; the answer comes later, not wrong.
- **Only at the speed it was recorded.** A record that turns too fast or a sped-up remix isn't recognized.
- **Remixes, edits and live versions are songs of their own.** Two transfers of one tape count as one recording.
- **On the ESP32-S31** its SIMD instructions do the comparing, on core 1 only, and only if a check at the start shows that they give what plain C gives. On Apple's chips NEON does it. Everywhere else plain C does.

How it was tried, with how many songs and in what kinds of rooms, is in Tape Deck's [SYNC.md](../../docs/SYNC.md), section 2a.

## Build and test

As an ESP-IDF component: copy this folder into your project's `components/`. Anywhere else:

```bash
cc -std=c11 -O2 -Iinclude src/tones.c src/print.c src/rough.c examples/which_song.c -lm -o which_song
```

The tests make up songs of their own, find them again in noise, and run the example:

```bash
sh test/run.sh
```

## License

[Apache License 2.0](../../LICENSE), like Tape Deck.
