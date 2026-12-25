#pragma once
/*
 * The label: a name and a place for one of our recordings, or a name for a tape. Quick picks and an on-screen
 * keyboard, over whatever screen it was opened from. Nothing asks for it. The same keyboard takes the password
 * of a Wi-Fi network, and the address and login of a music server. Call under the display lock.
 */
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

void ui_name_song(uint32_t id);              /* library id */
void ui_name_tape(const char *list);         /* file name of the tape, without .m3u8 */
void ui_name_wifi(const char *ssid);         /* the password for a network; NULL: its name as well, it hides that */
void ui_name_search(const char *text, void (*done)(const char *text));     /* for radio stations; done isn't called on CANCEL */
void ui_name_album(const char *text, void (*done)(const char *text));      /* the same, on a music server */
void ui_name_server(const char *text, void (*done)(const char *text));     /* its address */
void ui_name_login(const char *server, const char *user, void (*done)(const char *user, const char *pass));
void ui_name_scape(const char *text, void (*done)(const char *text));      /* a soundscape that is being made */
void ui_name_group(void (*done)(const char *text));                         /* the code of a Tape Deck group */
bool ui_name_open(void);
bool ui_name_can(uint32_t id);               /* a recording made here */
