# SoundCategories

**Says in words what a song sounds like: "Mood/Sad", "Style/Rock/Punk", "Instrument/Percussion/Bells".**

SoundCategories takes the small record that [SongParts](../songparts) leaves of a song and says which of 220 categories fit it, and how well. It is plain C with its tables compiled in: no files, no model and no network at run time, so a microcontroller can do it. It is part of [Tape Deck](../../README.md), whose search by sound stands on it. **It hasn't run on a real board yet.**

## What is in it

| | | |
|---|---|---|
| **The words** | 220 categories as paths, and a sentence for most of them: "Sounds like being by yourself" | [tags.h](include/soundcategories/tags.h), [says.h](include/soundcategories/says.h) |
| **The tables** | What each category sounds like: 322 directions of 256 numbers, with a border for each, and what is usual in a large library | [tags_data.c](src/tags_data.c) |
| **The rules** | From a record to a byte for each category: whether it fits, and how much | [tags.c](src/tags.c) |
| **Clusters** | Many sounds sorted into a few that are alike, for "sounds like this artist" | [clusters.h](include/soundcategories/clusters.h) |

The categories:

| Kind | How many | Such as |
|---|---|---|
| Mood | 45 | Sad, Sad/Lonely, Calm/Sleepy, Dark/Eerie |
| Style | 66 | Rock/Punk, Electronic/Trance, Classical/Baroque |
| Instrument | 23 | Piano, Guitar/Acoustic Guitar, Wind & Brass/Saxophone |
| Voice | 5 | Woman, Man, Choir, Talking, No Voice |
| Tempo | 2 | Slow, Fast |
| Sound | 9 | Acoustic, Warm, Noisy, Retro |
| Decade | 6 | Sounds like 60s hits |
| Group | 64 | Songs that sound alike, such as Pop Punk |

## How it decides

- **Several sounds for one word.** "Trance" isn't one sound, so a category has one direction or several, each with a border of its own. Nothing is ever compared with one average sound.
- **Each part of a song by itself.** A part that lands far inside a category brings the song in alone; parts at the border need more of the song behind them. An opera in the middle of a rock song doesn't take the rock away, and no song is averaged.
- **A broad category fits if a finer one does.** What has a trumpet has a wind instrument.
- **The file may have a say.** A genre that says "rock" counts, an album called "Original Soundtrack" does, and for New Wave and Grunge a list of bands.
- **By what is usual.** Each value is measured against a large library, so a library of piano music isn't all piano.

## Use it

**In an ESP-IDF or PlatformIO project,** copy this folder, [SongParts](../songparts) and [SongID](../songid) into `components/`. **Anywhere else,** compile `src/*.c` with SongParts' `src/record.c` and SongID's `src/song_id.c`, the three `include` folders and `-lm`.

```c
#include "soundcategories/tags.h"

uint8_t fits[TAGS];
tag_facts_t facts = { .genre = "Indie Rock", .album = "", .artist = "" };      /* what the file says; "" where it says nothing */
if (tags_of(record, &facts, fits)) {
    int sad = tags_find("Mood/Sad");
    if (fits[sad] & TAG_FITS) printf("sad, by %d of 127\n", fits[sad] & 0x7f);
}
```

`record` is what `songparts_describe` made. **It must come from model 1** (`TAG_MODEL`): CLAP as [SongParts' script](../songparts/tools/make_model.py) converts it, with SongParts' `model/ear.bin`. The tables here are directions in exactly those 256 numbers, so records of another model get no categories.

Sounds like an artist, with [clusters.h](include/soundcategories/clusters.h):

```c
sound_list_t l = { 0 };
int of[SOUND_SMALL];
for (each record of the artist) sound_list_add(&l, record, -1);
int large = sound_clusters(&l, of);            /* l.s[i].v is a sound now, of[i] its large cluster */
/* compare other songs with each: songparts_alike(l.s[i].v, songparts_record_sound(other, k)) */
free(l.s);
```

## Where the tables come from

A tool that isn't in this repository made [tags_data.c](src/tags_data.c): from the vectors that LAION's CLAP gives for words, from what it makes of the clips of OpenMIC-2018, where people have said which instruments play, and from what was in the charts of each decade. The averages are those of one library of 38,863 songs. See [NOTICE](../../NOTICE). So the categories can be used as they are, but not made anew from here.

## Test

```bash
sh test/run.sh
```

It makes records out of the categories' own directions, so what they should fit is known, and checks the words, what the file says, and the clusters. GitHub runs it on Linux with gcc and clang.

[Apache License 2.0](../../LICENSE), like Tape Deck.
