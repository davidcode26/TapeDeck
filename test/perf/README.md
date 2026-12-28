# How fast the search is

`test/perf` asks the search screen's questions over a made-up library the size of a large real one, and says for each how long it took, how much memory it held and how much it read from and wrote to the card.

```bash
sh test/perf/run.sh
```

That makes the library first (39,000 songs, about 180 MB on a disk and two minutes, once), then runs the questions. `sh test/perf/run.sh 5000` uses a smaller one, and a second argument says where to keep it. The numbers are printed and left in `perf.csv` beside the library. It runs on a Mac and on Linux; GitHub runs it on Linux with every push.

**It doesn't run in the ESP32-S31 emulator yet.** `perf.c` is written for both: what is counted is behind [perf.h](perf.h), and `perf_host.c` is the computer's way of counting. A `perf_esp.c`, a firmware that runs it, and a card image of the mock library are still to come.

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
| ms, cpu ms | By the clock, and the processor's time |
| peak KB | The most memory held at once, over what was held when the question began |
| kept KB | What is still held afterwards: caches. Below 0: something from before was given back |
| read KB, wrote KB | What the deck's code asked the card for, through `fread`, `fwrite` and the big-file reader. On a computer the system keeps files in memory, so the time says little about a real card; the amount read says more |

On a computer the memory is what the system's allocator set aside for the deck's own `malloc` calls; what the C library takes for an open file isn't in it.
