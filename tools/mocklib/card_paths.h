#pragma once
/* A deck's card as a folder of this computer. The deck's code keeps every song's whole path in its tables, "/sdcard/TapeDeck/Library/...", so tables
 * made in another place would be of no use on a card. Code compiled with this file in front (cc -include) opens whatever begins with /sdcard in the
 * folder that card_at() names instead, and so writes the tables a deck would have written. */
#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

void card_at(const char *folder);                            /* once, before the first file is opened */
int  card_stat(const char *path, struct stat *st);           /* stat, with a file's time as a deck reads it from a card: see card_paths.c */
const char *card_path(const char *path);                     /* where that is here. Good until the fourth call after it in the same thread */

#define fopen(p, m)       fopen(card_path(p), m)
#define opendir(p)        opendir(card_path(p))
#define stat(p, s)        card_stat(p, s)
#define access(p, m)      access(card_path(p), m)
#define remove(p)         remove(card_path(p))
#define rename(a, b)      rename(card_path(a), card_path(b))
#define mkdir(p, m)       mkdir(card_path(p), m)
#ifdef CARD_PATHS_OPEN                                       /* only for audiofiles/bigfile.c: elsewhere "open" is also the name of other things */
#include <fcntl.h>
#define open(p, ...)      open(card_path(p), __VA_ARGS__)
#endif
