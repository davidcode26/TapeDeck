#pragma once
/* What this app is, for whoever has it on their phone or their Mac: a page of the apps only, over the one that is open. Call under
 * the display lock. The app opens the project's page in a browser when github is called. */
#include "lvgl.h"
#define ABOUT_PAGE "github.com/davidcode26/TapeDeck"

void ui_about_open(lv_obj_t *screen, void (*github)(void));
