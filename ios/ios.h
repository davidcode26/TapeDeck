#pragma once
/* What the files of the iPhone app share. */
#include <stdbool.h>
extern char ios_docs[512];                              /* the folder that the Finder and the Files app show */
void ios_scan_soon(void);                               /* files.m: somebody may have put songs there */
void ios_files_start(void);
extern bool ios_new;                                    /* started for the first time */
void ios_devices_start(void);                           /* devices.m: headphones pulled out, calls */
void ios_volume(float v);                               /* main.m: the phone's own, 0..1 */
void ios_route_picker(void);                            /* iOS's list of speakers */
