# StreamDB

Tables on an SD card, and questions put to them as a graph of small steps. Rows flow through one at a time, so a million take as little memory as ten. No SQL and no server: one C file, made for a microcontroller with little memory and a slow card.

It is part of [Tape Deck](../../README.md), which keeps its play counts and the titles of its library in it, and uses it every day in its Mac and iPhone apps. **It hasn't run on a real board yet.** Its functions may still change while more of Tape Deck's library moves onto it.

```
table ──┐
        merge ── sum ── tee ── ...
sort ───┘                └──── into a new table
```

Measured on a Mac with 50,000 made-up songs, by its own test:

| | Time | Memory at most | Files open at most |
|---|---|---|---|
| Sorting all of them into a table, with 64 KB to sort in | 159 ms | 104 KB | 5 |
| Reading the table with the changes noted beside it | 14 ms | 90 KB | 3 |
| Any row of a list by its number | 0.012 ms | 22 KB | 1 |
| Where a title begins in a list sorted by title | 0.025 ms | 22 KB | 1 |
| Searching through all titles | 11 ms | 1 KB | 1 |
| Joining two tables and adding up counts | 209 ms | 104 KB | 6 |

A board's card is much slower than a Mac's disk; how fast it is there is still to be measured.

## What it does

- **A row** is a text, which may be made of columns, and two numbers: how often, and when last.
- **A table** is a file of rows in order. It ends with a checksum, so a table that is damaged or was cut short says so. A new table is written beside the old one and takes its place only once it is whole.
- **Steps** draw rows from the steps before them: read a table, take rows from your own function, merge, sort, add up, pick, change, join, keep the newest version of each thing, and show each row to another branch.
- **Sorting** takes the memory you give it; what doesn't fit goes to a few temporary files. It never has more than 6 files open.
- **Lists for a screen:** a table with a small index gives any row by its number, forwards or backwards, with one or two reads from the card, and finds where a text begins.
- **Changes** are added to a small file beside a table as they happen, so the table needn't be written anew each time. A change cut off by a power cut is passed over.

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

## What to expect

- **There is no index but the order.** A table answers quickly what its order answers. For another order, write another table.
- **One task at a time** for each table or list.
- **Nothing is changed in place.** A change is a note beside the table, or a new table.
- **A text is 1,400 bytes at most.**

## Build and test

As an ESP-IDF component: copy this folder into your project's `components/`. Anywhere else it needs a C11 compiler and files that can be read, written and renamed:

```bash
cc -std=c11 -O2 -Iinclude src/flow.c examples/count.c -o count
```

The tests build tables of 1,000 and 50,000 songs, damage them, cut the power in the middle of changes, and run the example. They measure memory with macOS's `malloc_size`, so they run on a Mac:

```bash
sh test/run.sh
```

## License

[Apache License 2.0](../../LICENSE), like Tape Deck.
