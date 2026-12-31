#pragma once
/* A memory stick as the card, for a board that has a USB socket but no card slot (FAT32 or exFAT). */
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

/* Waits so long for a stick and mounts it at root; never formats. One that comes later is mounted too, and one that is pulled is let go of */
esp_err_t usb_stick_mount(const char *root, int max_files, uint32_t wait_ms);
bool      usb_stick_there(void);
void      usb_stick_again(void);            /* the port off and on: a stick that has stopped answering may come back */
void      usb_stick_stalls(uint32_t *n, uint32_t *ms, uint32_t *lost);      /* how often it had stopped answering, how long the last time took, and how often it didn't come back by itself */
