#pragma once
/*
 * Settings screen (spec §9). Each row shows its current value; tapping it steps to the
 * next choice. Changes go to app_controller as TD_EVT_UI_SETTING, which applies and saves
 * them and calls ui_settings_refresh(). Called under the display lock (ui.c takes it).
 */
#include "lvgl.h"

lv_obj_t *ui_settings_create(void);
void      ui_settings_refresh(void);
void      ui_settings_update(const char *why_not);         /* the firmware update has moved on (app/update.h), or can't be done now */
void      ui_settings_set_info(const char *storage, const char *about);
