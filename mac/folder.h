#pragma once
/* The card as an ordinary folder of the Mac: these stand in for FatFs's calls of the same names. The deck's own code is led here by card.h, card.c's file calls by the names below. */
#include "ff.h"
FRESULT dk_open(FIL *f, const TCHAR *path, BYTE how);
FRESULT dk_close(FIL *f);
FRESULT dk_read(FIL *f, void *b, UINT n, UINT *got);
FRESULT dk_write(FIL *f, const void *b, UINT n, UINT *put);
FRESULT dk_lseek(FIL *f, FSIZE_t to);
FRESULT dk_truncate(FIL *f);
FRESULT dk_sync(FIL *f);
FRESULT dk_opendir(FF_DIR *d, const TCHAR *path);
FRESULT dk_closedir(FF_DIR *d);
FRESULT dk_readdir(FF_DIR *d, FILINFO *i);
FRESULT dk_mkdir(const TCHAR *path);
FRESULT dk_unlink(const TCHAR *path);
FRESULT dk_rename(const TCHAR *from, const TCHAR *to);
FRESULT dk_stat(const TCHAR *path, FILINFO *i);

/* dir: the music, which the Finder shows; own: the rest, in the app's private folder. false: it can't be read or written */
bool folder_use(const char *dir, const char *own);
bool folder_space(uint64_t *total, uint64_t *free_bytes);
