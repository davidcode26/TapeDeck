#pragma once
/* What stands for the kinds of filters, and for going back: 18 by 18, how much of each dot is covered. They take the colour they are given (image_recolor) */
#include "lvgl.h"

typedef enum {
    UI_ICON_ALBUM, UI_ICON_ARTIST, UI_ICON_DECADE, UI_ICON_BITS, UI_ICON_GENRE, UI_ICON_GROUP, UI_ICON_INSTRUMENT, UI_ICON_MOOD, UI_ICON_PLAYS,
    UI_ICON_SOUND, UI_ICON_STYLE, UI_ICON_TEMPO, UI_ICON_TRACK, UI_ICON_VOICE, UI_ICON_LIKE,
    UI_ICON_PATH, UI_ICON_FAN, UI_ICON_EAR, UI_ICON_WORDS, UI_ICON_UNDO, UI_ICON_RADIO, UI_ICON_WORLD, UI_ICON_NAME, UI_ICON_HEART, UI_ICON_LOVED,
    UI_ICONS
} ui_icon_t;
extern const lv_image_dsc_t ui_icons[UI_ICONS];
