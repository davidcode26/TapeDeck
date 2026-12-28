#pragma once
/* The card's files. On the board ESP-IDF leads the C library's file calls to FatFs; here these macros lead them to card.c, for the deck's own
 * code only. Paths are /sdcard/... as on the board. */
#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
FILE *card_fopen(const char *path, const char *mode);
int   card_fileno(FILE *f);                             /* a number of our own; -1 for other files */
int   card_fsync(int fd);
int   card_fstat(int fd, struct stat *st);
int   card_ftruncate(int fd, off_t n);
int   card_truncate(const char *path, off_t n);
int   card_stat(const char *path, struct stat *st);
int   card_access(const char *path, int how);
int   card_mkdir(const char *path, mode_t mode);
int   card_remove(const char *path);
int   card_rename(const char *from, const char *to);    /* as FatFs does: not over a file that is there */
DIR  *card_opendir(const char *path);
struct dirent *card_readdir(DIR *d);
int   card_closedir(DIR *d);
#ifndef CARD_C
#undef fileno
#define fopen(p, m)     card_fopen(p, m)
#define fileno(f)       card_fileno(f)
#define fsync(fd)       card_fsync(fd)
#define fstat(fd, st)   card_fstat(fd, st)
#define ftruncate(fd, n) card_ftruncate(fd, n)
#define truncate(p, n)  card_truncate(p, n)
#define stat(p, st)     card_stat(p, st)
#define access(p, how)  card_access(p, how)
#define mkdir(p, m)     card_mkdir(p, m)
#define remove(p)       card_remove(p)
#define rename(a, b)    card_rename(a, b)
#define opendir(p)      card_opendir(p)
#define readdir(d)      card_readdir(d)
#define closedir(d)     card_closedir(d)
/* and what goes to FatFs directly, to folder.c. A folder of the Mac has no handles (ff.h, tools/fatfs_patch), and finds a path without them */
#define CARD_BY_PATHS 1
#define f_open      dk_open
#define f_close     dk_close
#define f_read      dk_read
#define f_write     dk_write
#define f_lseek     dk_lseek
#define f_truncate  dk_truncate
#define f_sync      dk_sync
#define f_opendir   dk_opendir
#define f_closedir  dk_closedir
#define f_readdir   dk_readdir
#define f_mkdir     dk_mkdir
#define f_unlink    dk_unlink
#define f_rename    dk_rename
#define f_stat      dk_stat
#endif
