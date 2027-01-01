#pragma once
/*
 * Which device this is, for what several devices will share (docs/SYNC.md, 4): each only writes to a folder of its own,
 * TapeDeck/Sync/<name>-<4 hex digits>/. The name is made once and kept in TapeDeck/device.txt, so it goes with the card.
 * Portable C.
 */
#include <stdbool.h>
#include <stddef.h>

/* Its folder, which is there afterwards. root: the TapeDeck folder. false: the card can't be written to */
bool device_dir(const char *root, char *out, size_t cap);
/* The device a folder of Sync/ belongs to, to be read by people: "deck-3f2a" */
const char *device_name(const char *dir);
/* The others have copies of what is in dir, its folder: its next edition tells them to throw those away (net/share.h). Before anything is erased */
bool device_next_edition(const char *dir);
