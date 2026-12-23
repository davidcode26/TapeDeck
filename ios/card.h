#pragma once
/* The card's files on the phone: ordinary ones, no card image. The deck's own code is led here for whatever takes a path;
 * card.c says where each goes. */
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
FILE *card_fopen(const char *path, const char *mode);
int   card_open(const char *path, int how, int mode);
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
#define fopen(p, m)     card_fopen(p, m)
#define open            card_open                       /* a word, not a call: the pages have a member of that name */
#define truncate(p, n)  card_truncate(p, n)
#define stat(p, st)     card_stat(p, st)
#define access(p, how)  card_access(p, how)
#define mkdir(p, m)     card_mkdir(p, m)
#define remove(p)       card_remove(p)
#define rename(a, b)    card_rename(a, b)
#define opendir(p)      card_opendir(p)
#define readdir(d)      card_readdir(d)
#define closedir(d)     card_closedir(d)
#endif
