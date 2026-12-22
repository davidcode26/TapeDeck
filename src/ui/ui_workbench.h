#pragma once
/*
 * The workbench: background jobs and what starts them.
 *   jobs      what is waiting, running and done (work/jobs)
 *   convert   WAV recordings to Opus: pick some, a bitrate, and whether the WAV goes afterwards
 *   clean up  songs on tapes that the connected music server no longer has
 *   effects   equalizer, compressor, reverb or the speech filter on one song, heard while the sliders move, saved as a new file
 * Everything is called under the display lock (ui.c takes it).
 */
#include "lvgl.h"

lv_obj_t *ui_workbench_create(void);
void      ui_workbench_open(void);           /* at the jobs, just before the screen shows */
void      ui_workbench_refresh(void);        /* a job has moved on, or the library changed */
void      ui_workbench_note(const char *msg);
