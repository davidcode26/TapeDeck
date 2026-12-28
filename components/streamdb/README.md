# StreamDB

Tables on an SD card, and questions put to them as a graph of small steps. Rows flow through one at a time, so a million take as little memory as ten. No SQL and no server: one C file of 1,260 lines, made for a microcontroller with little memory and a slow card.

It is part of [Tape Deck](../../README.md), which keeps its library in it: the songs with what changed since as notes; lists of them in order by title, by album, by genre and by where they came from, which the screen and the player read a few rows at a time; tables that find a song by its file or by its folder and name, so that no path stays in memory; the pairs of songs that are one; and the play counts. **It hasn't run on a real board yet.**

![How StreamDB works. On the card a table is a file of rows in order that ends with a checksum; changes are added to a small file of notes beside it. A question is a graph of small steps: the table and the sorted notes are merged, the newest version of each thing is kept, a tee writes a new table beside the old one, and your loop draws one row at a time. A new table takes the old one's place only once it is whole. A table with a small index gives any row by its number](docs/how-it-works.svg)

## How it works

1. **A table is a file of rows, kept in order.** A row is a text, which may be made of columns, and two numbers: how often, and when last.
2. **A question is a graph of small steps,** laid out in C: read a table, merge two, add up, join, keep the newest of each thing. Your loop asks the last step for a row; that step asks the one before it. Nothing is loaded first.
3. **A change is a note,** added to a small file beside the table. The next question merges the notes in. Now and then the result is written as the new table, and the notes can go.
4. **Nothing is changed in place.** A new table is written beside the old one and takes its place only once it is whole, so a power cut leaves either the old table or the new one.

## How fast, and with how much memory

Measured on a Mac with 50,000 made-up songs, by its own test:

| | Time | Memory at most | Files open at most |
|---|---|---|---|
| Sorting all of them into a table, with 64 KB to sort in | 159 ms | 104 KB | 5 |
| Reading the table with the changes noted beside it | 14 ms | 90 KB | 3 |
| Any row of a list by its number | 0.012 ms | 22 KB | 1 |
| Where a title begins in a list sorted by title | 0.025 ms | 22 KB | 1 |
| Searching through all titles | 11 ms | 1 KB | 1 |
| Joining two tables and adding up counts | 209 ms | 104 KB | 6 |
| Writing a grid of 160 columns, with 150 KB allowed | 69 ms | 80 KB | 1 |
| Which songs fit three of its columns | 1.6 ms | 4 KB | 1 |

A grid with one real library, 22,559 songs and 157 columns (moods, styles, instruments), takes 3.6 MB. 200 questions of one to three columns were put to it: each read 35 KB, in 9 pieces of 4 KB, or in 36 of 1 KB if it was written with a quarter of the memory.

A board's card is much slower than a Mac's disk; how fast it is there is still to be measured.

## Why not SQLite

I tried SQLite first. It is as solid as its name, and what Tape Deck keeps (songs, files, plays, tapes) is linked the way a relational database likes it. For a board with 16 MB of memory, an SD card formatted as FAT, and a handful of questions that never change, it still came out second. Measured on a Mac with 50,000 songs and 365,000 plays, ten years of listening:

| | SQLite, held to small settings | Tables that flow |
|---|---|---|
| *Most played*, the first 100 | 0.3 to 0.4 MB of memory | 9 KB |
| Writing down one play | 24 KB in 15 writes, waiting for the card 4 times | a line of about 150 bytes added at the end |
| Sorting everything once | 1.3 to 1.5 MB | 76 KB |
| Its code in the firmware | 590 to 750 KB, by [its own figures](https://sqlite.org/footprint.html) | 12 KB, in the build for the board |

The right column is from the 60-line trial that came before StreamDB; what StreamDB itself needs today is in the table further up. All of it was measured on a Mac, none on a board. The trials are written up in [Tape Deck's notes](../../docs/SYNC.md#text-files-or-sqlite).

What decided it:

- **Memory.** The deck's memory is for sound. A question that takes 9 KB instead of 400 can run while the deck records.
- **Writes.** Every write wears an SD card and can be cut off. One play is one short line added at the end of a file, not 15 writes into the middle of one.
- **Power cuts on FAT.** FAT has no journal. SQLite is only as safe there as the card is honest about what it has written ([how to corrupt a database](https://sqlite.org/howtocorrupt.html)). A file that only grows, and a table that is replaced whole, need much less from the card.
- **The tables aren't what is kept.** In Tape Deck the lasting record is plain text files that only grow, which several devices can merge by adding lines. The tables are made from them and can be made again if one is damaged. Two SQLite databases can't simply be copied over each other.
- **No SQL to read while the deck runs.** Nothing is taken apart, understood and planned. That saves the code and the memory for it.

What SQLite does better, and StreamDB doesn't do at all:

- **Any question, asked in a line of SQL.** Here each question is a graph written in C, and nobody picks the best way for you.
- **Indexes.** A table here answers quickly only what its order answers. A question by another order needs a second table in that order.
- **Changes in place, and several changes that hold or fail together.**
- **Twenty-five years of testing** on every kind of machine. StreamDB is new, and has run on Macs and iPhones only.

So: with memory to spare, a file system with a journal, or questions you can't name in advance, use SQLite. StreamDB is for the other case: a small machine, a slow card, and a few questions known when the firmware is written.

## What it does

- **A row** is a text, which may be made of columns, and two numbers: how often, and when last.
- **A table** is a file of rows in order. It ends with a checksum, so a table that is damaged or was cut short says so. A new table is written beside the old one and takes its place only once it is whole.
- **Steps** draw rows from the steps before them: read a table, take rows from your own function, merge, sort, add up, pick, change, join, keep the newest version of each thing, and show each row to another branch.
- **Sorting** takes the memory you give it; what doesn't fit goes to a few temporary files. It never has more than 6 files open.
- **Lists for a screen:** a table with a small index gives any row by its number, forwards or backwards, with one or two reads from the card, and finds where a text begins.
- **Grids:** a byte for every thing in each of many columns, such as how well every song fits every mood. A question reads only the columns it is about, and passes over what was ruled out before. What fits is a set with one bit for each thing: 3 KB for 22,559 songs.
- **Grids that keep up:** a big grid and a small one beside it for the things that came since, asked as one. The big one is written anew only when the small one has grown, so a few new songs don't cost a whole grid.
- **Changes** are added to a small file beside a table as they happen, so the table needn't be written anew each time. A change cut off by a power cut is passed over. `flow_now` gives the table as it is now, in order. `flow_noted` does the same without sorting, and so without writing to the card, for a start where the order doesn't matter.
- **Tables fed by logs:** a table of sums made from files that only grow. It remembers how far each file was read, so the next time only the added lines are read, and it notices when a file was changed behind its back.

All of it is in [flow.h](include/streamdb/flow.h), with what each step expects.

## How to use it

Counting how often each line was seen, and going on from the table of the last time:

```c
flow_t *f = flow_sort(flow_calls(line, stdin), 64 * 1024, "count.sort");   /* the new rows, in order */
flow_t *old = flow_table("count.tbl", NULL, 0);                            /* NULL: no table yet */
if (old) f = flow_merge(old, f);
f = flow_sum(f);                                                           /* the same text: one row */
flow_out_t *out = flow_out("count.tbl", NULL, 0);
f = flow_tee(f, flow_put, out);                                            /* every row also goes into the new table */

flow_row_t r;
while (flow_next(f, &r)) printf("%u\t%.*s\n", r.n, (int)r.len, r.text);
const bool ok = flow_ok(f);
flow_free(f);
flow_done(out, ok);                                                        /* only now the new table replaces the old one */
```

That is [examples/count.c](examples/count.c), whole.

### A table kept up to date from logs

When the lines come from files that only grow, `flow_logs` does the bookkeeping: where each file was read to, and whether the table can still be trusted.

```c
flow_log_t files[] = { { .path = "/sd/log/2026-12.txt", .name = "2026-12.txt", .size = size } };
flow_logs_t *l = flow_logs("count.tbl", 1, files, 1, false);               /* NULL: the table can't be taken */
if (!l) l = flow_logs("count.tbl", 1, files, 1, true);                     /* so every file is read from its beginning */

flow_t *f = flow_logs_rows(l, added, &files, 64 * 1024, "count.sort", 16384);
while (flow_next(f, &r)) ...                                               /* the table's rows and the new ones, as one */
const bool ok = flow_ok(f);
flow_free(f);
flow_logs_done(l, ok);
```

`added` is your function: it reads each file from `files[i].from`, gives a row for each line, and sets `files[i].to`. The table isn't taken if it is missing, damaged or of another version, or if a file is gone, shorter, or differs just before where it was read to. With fewer new bytes than the last argument the table isn't written again, which spares the card. Tape Deck counts plays from its listening history this way.

## What to expect

- **There is no index but the order.** A table answers quickly what its order answers. For another order, write another table. A grid answers by any of its columns, but reads that whole column.
- **One task at a time** for each table or list.
- **Nothing is changed in place.** A change is a note beside the table, or a new table.
- **A text is 1,400 bytes at most.**
- **A grid has no notes beside it:** when things are added, it is written anew, or they go into a small grid beside it (`flow_pair`). Bringing such a pair up to date takes 16 bytes of memory for each thing.

## Build and test

As an ESP-IDF component: copy this folder into your project's `components/`. Anywhere else it needs a C11 compiler and files that can be read, written and renamed:

```bash
cc -std=c11 -O2 -Iinclude src/flow.c examples/count.c -o count
```

The tests build tables and grids of 1,000 and 50,000 songs, damage them, cut the power in the middle of changes, and run the example. They measure memory with what the system's `malloc` says a block takes, and run on a Mac and on Linux; GitHub runs them on Linux at every push:

```bash
sh test/run.sh
```

## License

[Apache License 2.0](../../LICENSE), like Tape Deck.
