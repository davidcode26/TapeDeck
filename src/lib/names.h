#pragma once
/*
 * What people call the devices of a group: "Pixel 11" for android-3f2a. Each device writes its own to Sync/<device>/name.tsv, which goes to the others
 * with the rest (net/share.h). The last whole line counts, and a line is only added when the name has changed. The name in device.txt stays what
 * folders and everything else go by, so a device can be renamed at any time.
 * Any task. Portable C.
 */
#include <stdbool.h>
#include <stddef.h>

#define NAMES_TEXT 40
void names_init(const char *root, const char *mine);         /* mine: what this one is called now. Reads those of the others */
void names_came(void);                                       /* something came from another device: reads them again */
/* The asking task, when it has found one: its host on the network, "Annas-iPhone.local". True: that is new. It counts where the device itself says
 * nothing, or only "iPhone", as iOS has it */
bool names_host(const char *device, const char *host);
void names_of(const char *device, char *out, size_t cap);    /* "Pixel 11"; two of one name: "iPhone (b0cc)"; not known, as of an older version: "Android (3f2a)" */
#ifdef TD_APP
void app_device_called(char *out, size_t cap);               /* the system's name for this phone or computer. "": it doesn't say */
#endif
