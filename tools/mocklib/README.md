# A made-up library

Makes a music library that is shaped like a large real one but takes almost no room, to try Tape Deck with tens of thousands of songs:

```bash
sh tools/mocklib/make.sh FOLDER 39000
```

`FOLDER/Music` gets the files and `FOLDER/TapeDeck` what a deck has after reading and hearing them. It needs Python 3 and a C compiler, and takes about 180 MB on a disk for 39,000 songs: the files are a few hundred bytes each, but each takes a block.

What the two parts do, and how the made-up sounds are tuned, is in [test/perf/README.md](../../test/perf/README.md), which is what uses it. Every name in it is invented, and the same seed (a third argument) gives the same library.
