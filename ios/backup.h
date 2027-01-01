#pragma once
/* backup.m: the songs in the device's backups, or left out of them */
#include <stdbool.h>
bool backup_songs(void);                                /* they are in */
void backup_songs_set(bool in);
void backup_look(void);                                 /* new folders may have come */
void backup_start(const char *dir);                     /* the folder with the songs; again when it is another one */
