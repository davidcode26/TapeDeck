# SongParts

**Finds the parts of a song and says which of them are the same sound again: A, B, A, C, A'.**

SongParts is given a song's sound and works out where it changes, to about a tenth of a second, and which parts come back. It is plain C, and it knows nothing of files, tags or music libraries. It is part of [Tape Deck](../../README.md) and will be what its search by sound stands on. **No app uses it yet, and it hasn't run on a real board.**

## What it does

- **Finds the changes.** What counts as a change comes from the song itself: in a quiet piano piece a small one does, in a DJ's mix only a large one. Slow changes are found too, and are placed in their middle.
- **Knows a transition from a part.** Where one part ends before the next has settled, the seconds between them belong to neither. Fades are transitions too: at the beginning, at the end, and where the sound goes down and comes up again in the middle.
- **Says what to listen to.** It lists stretches of up to 10 seconds, none of them across a change. A model such as [CLAP](https://github.com/LAION-AI/CLAP) describes each as a vector.
- **Gives the parts their letters.** Every part is compared with every other one of the song. One that comes back keeps its letter; one that comes back changed gets a mark: A, then A'.
- **Finds hidden tracks.** Silence is no part of a song, and after 30 seconds of it another song begins, with letters of its own.
- **Gives each part one vector,** to compare it with the parts of other songs.
- **Makes what CLAP hears.** If you ask for it, the library prepares the sound for the model as well: 64 bands from low to high, a hundred times a second, as CLAP's own code makes them. The song is read only once.
- **Leaves a small record.** The parts and how each different one sounds take about 1.3 KB a song. Reading and comparing records needs no model, no sound and no memory, so a small device can do it.

## What it isn't

- **There is no model in it.** Without one you get the changes and the pieces, but no letters. The model runs where there is room for it, on a phone or a computer; a small device can be sent the finished records.
- **It doesn't say verse or chorus.** A letter says "this sound again", not what the part is for.
- **It listens to whole songs,** not to a stream that goes on: what counts as a change is only known at the end.
- **It doesn't find every crossfade.** Where one song comes in while the other goes, with no dip in the loudness, it can't be told from music that changes by and by. A long one may be taken for a part.

## How it works

1. **Sound becomes prints.** [AudioPrints](../audioprints) says eight times a second how much there is of each of 36 tones; that and the loudness are all that is kept, about 180 bytes for each second.
2. **The song is taken apart into short blocks** at its moments of greatest change, and blocks that are alike are put into groups.
3. **Every moment goes to the group it is like,** where changing over has to be worth it. Then each change is pinned down between the old sound and the new one.
4. **The model describes the pieces** (that is up to you), and pieces are grouped once more by its vectors. What counts as alike goes by the song here, too.
5. **A record keeps 256 numbers of one byte** for each different part, out of the model's vector. Which 256, you decide with a matrix; the main directions of many vectors (PCA) do well.
6. **A letter changes easily where the sound changes suddenly,** and only with much to say for it where it changes slowly.

## How well it does

It was first worked out in Python on one music library, and this library was compared with that, before it knew about fades:

| | |
|---|---|
| The same pieces, in 300 songs (22.7 hours) | 295 songs; 99.9% of all edges within 0.2 s |
| The same letters, with the vectors of 1,938 songs | 99.9% of the songs |
| Time to find the pieces, on a Mac with M4 Pro | about 0.25 s a song |
| Time to find the letters, there | about 2 ms a song |
| What the model hears, against CLAP's own code, at 48 kHz | at most 0.01 dB off |
| What the model says at the same places of 40 songs, against the first one | likeness 0.999 in the middle, 0.98 at worst |
| Size of the records of those 40 songs | 1.3 KB on average, 2.5 KB at most |
| Time for a whole record, there, songs of 4.6 minutes on average | about 0.3 s a song, and as much again for the model |

The model there was CLAP (`laion/larger_clap_music_and_speech`), made smaller and run by Core ML. That says it does what the first one did, not how often a person would put an edge elsewhere. That was judged by ear only.

## Put it into your project

**In an ESP-IDF or PlatformIO project,** copy this folder and [AudioPrints](../audioprints) into `components/`. **Anywhere else,** compile `src/*.c` and AudioPrints' `src/tones.c` and `src/print.c`, with both `include` folders and `-lm`.

```c
#include "songparts/songparts.h"

songparts_t *s = songparts_create(44100, 2);
while ((n = read_sound(pcm))) songparts_feed(s, pcm, n);          /* 16 bits, pieces of any size */

const songparts_listen_t *l;
int n = songparts_listens(s, &l);
for (int i = 0; i < n; i++) my_model(l[i].from, l[i].secs, vectors + i * DIM);

const songparts_part_t *p;
char name[SONGPARTS_NAME];
int parts = songparts_letters(s, vectors, DIM, mean, &p);         /* mean: the average vector of many songs */
for (int i = 0; i < parts; i++) printf("%.1f s: %s\n", p[i].from, songparts_name(&p[i], name));
songparts_destroy(s);
```

Or let the library ask the model, and keep only the record:

```c
#include "songparts/record.h"

songparts_t *s = songparts_create(44100, 2);
songparts_spectra(s);                                             /* before the first sound; keeps 13 KB for each second */
while ((n = read_sound(pcm))) songparts_feed(s, pcm, n);

songparts_model_t m = { .hear = my_model, .dim = 512, .mean = mean, .base = base, .version = 1 };
size_t size;
uint8_t *rec = songparts_describe(s, &m, &size);                  /* save it, send it; free it */
songparts_destroy(s);

float same = songparts_alike(songparts_record_sound(rec, 0), songparts_record_sound(other, 0));
```

All of it is in [songparts.h](include/songparts/songparts.h) and [record.h](include/songparts/record.h). [examples/parts.c](examples/parts.c) is a whole program: it takes a WAV file and has a simple stand-in for the model.

## Tests

```bash
sh test/run.sh
```

They make songs whose parts are known and look for them: at five sample rates, in stereo, in pieces of odd sizes, with silences, a hidden track and two hours of a mix. What the model hears is compared with numbers from CLAP's own code, at five sample rates, and records are made, read, compared and broken.

[Apache License 2.0](../../LICENSE), like Tape Deck.
