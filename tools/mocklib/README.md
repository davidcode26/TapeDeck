# A made-up library

Makes a music library that is shaped like a large real one but takes almost no room, to try Tape Deck with tens of thousands of songs:

```bash
sh tools/mocklib/make.sh FOLDER 39000
```

`FOLDER/sdcard` gets what a deck's card would hold: the files in `TapeDeck/Library` and, beside them, what a deck has after reading and hearing them. It needs Python 3 and a C compiler, and takes about 230 MB on a disk for 39,000 songs: the files are a few hundred bytes each, but each takes a block. The tables name the songs as a deck does (`/sdcard/TapeDeck/Library/...`) and hold their times as a card gives them, so a deck takes the card as its own.

To put it on a card image for an emulator, with the firmware's own FatFs and no system tools:

```bash
sh tools/mocklib/make_card.sh FOLDER card.img
```

That is exFAT and 2048 MB unless a size and `fat32` follow. The image is sparse: it takes under 1 GB.

The folders are laid out as a real library of that size that grew over many years, from counts of one (numbers only, in `make_library.py`): how many folders a folder holds and how many songs, at each depth. So there is one folder with thousands of names, thousands of albums with a single song, artist folders that hold only folders and pictures, discs, empty folders, and files that are no songs.

What the two parts do, and how the made-up sounds are tuned, is in [test/perf/README.md](../../test/perf/README.md), which is what uses it. Every name in it is invented, and the same seed (a third argument) gives the same library.
