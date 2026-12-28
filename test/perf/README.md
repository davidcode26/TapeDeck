# How fast the search is

`test/perf` asks the search screen's questions over a made-up library the size of a large real one, and says for each how long it took, how much memory it held and how much it read from and wrote to the card.

```bash
sh test/perf/run.sh
```

That makes the library first (39,000 songs, about 180 MB on a disk and two minutes, once), then runs the questions. `sh test/perf/run.sh 5000` uses a smaller one, and a second argument says where to keep it. The numbers are printed and left in `perf.csv` beside the library. It runs on a Mac and on Linux; GitHub runs it on Linux with every push.

## In the ESP32-S31 emulator

```bash
sh test/perf/emu.sh
```

This needs Espressif's [esp-emu](https://github.com/espressif/esp-emulator) in the PATH (or its place in `ESP_EMU`) and PlatformIO. It makes a card image of the same library with the firmware's own FatFs ([make_card.sh](../../tools/mocklib/make_card.sh)): exFAT, 2 GB, which takes under 1 GB on a disk. Then it builds a firmware that asks the questions instead of starting the deck (`pio run -e perf`: no screen, no sound, no network) and runs it with a copy of that card. What the chip prints is left in `emu.txt` beside the library.

| | |
|---|---|
| `SCAN=1` | After the questions, also what a deck does with the card's folders when it starts: the folder with the most names listed, 200 songs in it opened by their paths and then where the listing found them (see below), the whole card looked through for changed files, and the same again while a file is written into the library, which must make the look begin anew once and still find every song. `SCAN OK` at the end |
| `SCAN=only` | Only that, without the questions |
| `ONLY=sounds` | Only the questions with that word in their names, for trying something out. The whole firmware is built anew when this changes |
| `LOCKS=1` | A firmware that notes who takes locks while a question runs: a list of the callers at the end, and before each row a line `STEP` with how many critical sections, mutexes and recursive mutexes it took. It is slower, so its other numbers don't count |
| `PLATFORMIO_BUILD_FLAGS=-DLIB_SPINLOCKS=1` | The library's own locks as spinlocks instead of FreeRTOS mutexes (`src/lib/library.c`); off otherwise |
| `TRACE=1` | Leave the emulator's trace in `trace.json`: which task ran when, and the addresses the processor was at most often, with their functions |
| `CARD_FS=fat32`, `CARD_MB=4096` | Another file system or size for the card |
| `PSRAM=16M`, `TIMEOUT=900s` | Passed on to the emulator |

What these numbers are worth:

- **Time**: the same firmware and card give the same numbers every run, so a change shows. But the emulator isn't exact about how long instructions or the card take. Compare questions with each other and runs with earlier runs; don't read them as a real board's milliseconds.
- **Memory**: how much the code asks for is real. Where it lands isn't proof: the emulator's chip memory may be laid out differently from the real chip's, so "chip KB" shows which share stays out of PSRAM, not whether it fits.
- **Card**: whole sectors as the driver reads them, so the file system's own reading is counted, which the computer's run leaves out.

## Where it started, and where it is

![How long each step takes, at the start and on December 28, 2026](../../docs/speed.svg)

All 75 steps give the same number of results in both runs. Together, on the emulated chip:

| | At the start | Now |
|---|---|---|
| A real board, estimated | 974 s | 75 s |
| Processor time | 142 s | 18 s |
| Read from the card | 2.2 GB | 172 MB |
| Commands to the card | 723,316 | 48,456 |
| Most memory held at once by a step | 3.9 MB | 3.9 MB |

What changed:

- **Typed words for a track or a path**: their tables are read once from first to last, instead of looking up each song's row.
- **What sounds like an artist**: the S31's SIMD does the comparing, one pass through the records is gone, and which song a record belongs to is found without taking the library's lock.
- **What is heard in a song**: from the song's own record, instead of a row out of every column of a large table.
- **Opening the library, and what sounds like something**: large tables are read in aligned pieces of 64 KB, which the card's driver takes in one or two commands. Tables that are only asked now and then aren't read from first to last to see whether they are whole: each piece is checked when it is asked for.
- **Is every song still there?** Folders and files are opened by handles, which a change to the file system made possible (below), and held against what the last look found. The start had no such list, so every look was like its first.

### What the change to the file system did

FatFs, the file system in ESP-IDF, knows a file only by its path, and it finds a path by reading: the list of artists from its beginning until the artist is there, the artist's folder until the album is there, the album's until the song is. The look through the card did that again for every folder it came to, though its own listing had just been at that very place. (What it wants to know of the files, their size and date, is in the listing.) That is most of the 64 minutes, 3.5 million commands to the card and 1.8 GB for a card on which nothing had changed.

`tools/fatfs_patch` lets a listing hand out a handle with each name: where on the card that file or folder is. Opening it by the handle looks for nothing. The second part of the chart shows this alone, in one build, with 200 songs of a folder with 4,622 names:

| | By their paths | By their handles |
|---|---|---|
| A real board, estimated | 121 s | 2.4 s |
| Commands to the card for each song | 559 | 11 |
| Read from the card | 55 MB | 1.2 MB |

A handle would be dangerous if the card changed behind its back, so the patched file system notes when a name comes into a folder or leaves it, and refuses the handles from before. The look then begins anew: with a song being saved in the middle of it, it took 43 s instead of 24 s and still found every song.

The rest of the way, from 100 s for the first look to 24 s for those after it, isn't the file system's: it is the list of what the last look found, in the order in which the card itself lists things. And the search's steps don't gain from the handles. They read a few large tables, and got faster by the changes above.

Both runs had the same card image, on exFAT, and the same test. The start is the code of commit `425131e` with one line from later: without it the search broke off in `sound_clusters`. The estimate counts a millisecond for each command to the card, which may be too much where the card reads on in order, so the largest numbers of the start are the least certain. Every number is in [speed.csv](../../docs/speed.csv). To draw it from two runs of your own, with `SCAN=1`:

```bash
python3 test/perf/chart.py BEFORE.txt NOW.txt docs
```

## The library it runs on

[tools/mocklib](../../tools/mocklib) makes it, and can be used by itself:

```bash
sh tools/mocklib/make.sh FOLDER 39000
```

- **`make_library.py`** writes the files: tiny FLAC and MP3 files with real tags and a stated length but no sound, under invented names. Artists with a handful of songs and a few with hundreds, compilations in numbered series, soundtracks, 60 genres, years, copies of the same recording. Four soundscapes are the songs that can be played. Nothing in it comes from anybody's library.
- **`mock_sounds.c`** reads them as a deck would and makes up what a deck would know after listening: a record of each song's parts and how they sound, and the tables of which songs fit which category. No model runs. Each song is given a style, a mood or two, an instrument and so on, and its record is built from those categories' own directions. How often each is chosen is tuned until about as many songs fit a category as in a large real library, going by the share that [SoundCategories](../../components/soundcategories)' tables give for it. It prints how close that came: most kinds within a factor of 1.1 to 1.3 for a category, instruments within 2.

## What is asked

The questions follow a real list of saved filters, with the mock library's names in place of real ones:

| | |
|---|---|
| Getting ready | Opening the library, the records and tables, and the search |
| Headings | Sound groups, release years, decades by sound, every album, every artist, instruments, styles |
| Saved filters | A sound group and its albums; an artist with 24 albums; compilations found by words of their name, by decade; a genre and its albums; soundscapes |
| By sound | One mood; a mood and an instrument; three at once; one or another, without a style |
| Like something | What sounds like an artist, like a song; a song's parts and which of them fit; what is heard in a song |
| Typing | Track, a letter at a time; Path; Artist; Album |
| Playing | The order for playing; a tap on a song: its tags and the first second of its sound |

Each is asked twice: the first time reads what it needs, the second shows what is at hand by then.

## What the columns mean

| | |
|---|---|
| results | How many songs, headings or values came back |
| board ms | In the emulator only, and a guess: how long a real board might take by the clock. It is the processor's time below, a millisecond for every command to the card, and the bytes at 20 MB a second (`PERF_CARD_ASK_US`, `PERF_CARD_KBS` in [perf.c](perf.c)). No card has been measured with Tape Deck yet: 20 MB a second is what four data lines at 40 MHz can carry, and [Espressif's own benchmark](https://github.com/espressif/esp-idf/blob/master/examples/storage/perf_benchmark/README.md) comes to about 0.7 ms for a read of a sector or less and 4 ms for one of 16 to 64 KB. The emulator counts cycles but not what a cache miss or PSRAM costs |
| ms | How long the processor worked on it. On a board this is counted, not measured: the cycles below divided by the clock rate. On a computer the system says it |
| Mcycles | On a board: millions of processor cycles the test's task ran, read from the chip's cycle counter at every tick and summed |
| clock ms | By the clock, from asking to the answer. On a board the difference from ms is mostly waiting for the card |
| peak KB | The most memory held at once, over what was held when the question began |
| kept KB | What is still held afterwards: caches. Below 0: something from before was given back |
| in use KB | All the memory in use after the question: the RAM the search and the library hold by then |
| chip KB | On a board: how much of that is in the chip's own memory instead of PSRAM |
| read KB, wrote KB | What the deck's code asked the card for, through `fread`, `fwrite` and the big-file reader. On a computer the system keeps files in memory, so the time says little about a real card; the amount read says more |
| commands | On a board: in how many pieces that was asked for. For a card this counts for more than the bytes: one large read is far quicker than many small ones |

On a computer the memory is what the system's allocator set aside for the deck's own `malloc` calls; what the C library takes for an open file isn't in it.

## Folders and files opened where a listing found them

FatFs opens a path by looking for each of its names from the beginning of its folder, so walking a card by paths reads the same folders again
and again: in a folder of 4,000 names, opening 200 files that way reads tens of megabytes. `tools/fatfs_patch` adds handles to the project's
copy of FatFs (described in its `ff.h`): a listing gives one for each item, a path can be turned into one, and a folder or a file is opened by
its handle without any looking. A handle holds until a name comes into its folder or leaves it; after that it is refused, and a listing under
way ends with an error. The deck's look through the card uses them, and begins anew when that happens. `tools/mocklib/make_card.sh` checks all
of it on every image it makes, for exFAT and FAT32, and `SCAN=1` measures it.

What a look finds it writes to `Tables/walk.tbl`, in the order it came to it, which is the card's own. The next look is held against that row by
row, so a file that hasn't changed costs no look into the library's other tables. `SCAN=1` measures both: a look without that table, and one with it.
