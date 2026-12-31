#include "app/psram.h"
#include "ui/ui_delete.h"
#include "ui/ui_details.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "rec/recorder.h"      /* TD_TAPE_DIR */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C_NOTE     lv_color_hex(0xF7F1E1)      /* a paper note, as in the history */
#define C_NOTE_INK lv_color_hex(0x2B2A33)

enum { KEEP, DELETE, WITH_SONGS };

static struct {
    lv_obj_t   *ask;
    td_delete_t what;
    uint32_t    id;
    void      (*done)(uint32_t id);
} s IN_PSRAM;

static void on_answer(lv_event_t *e)
{
    const int a = (int)(intptr_t)lv_event_get_user_data(e);
    if (a != KEEP) {
        s.what.songs = a == WITH_SONGS;
        td_post(TD_EVT_UI_DELETE, &s.what, sizeof s.what);
        if (s.done) s.done(s.id);
    }
    lv_obj_delete_async(s.ask);
    s.ask = NULL;
}

static void answer(lv_obj_t *note, int x, int w, lv_color_t c, const char *t, int a)
{
    lv_obj_t *l, *b = up_button(note, x, 176, w, 46, t, &l, on_answer, (void *)(intptr_t)a);
    lv_obj_set_style_bg_color(b, c, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_text_color(l, C_NOTE, 0);
}

static lv_obj_t *question(const char *title, const char *text)
{
    if (s.ask) lv_obj_delete_async(s.ask);
    s.ask = up_box(lv_layer_top(), 0, 0, UI_UP_W, UI_UP_H, lv_color_black(), 0);
    lv_obj_move_to_index(s.ask, ui_details_shown() ? 1 : 0);  /* over the song's note, under the dark screen */
    lv_obj_set_style_bg_opa(s.ask, LV_OPA_60, 0);
    lv_obj_set_clickable(s.ask, true);
    lv_obj_t *note = up_box(s.ask, 12, (UI_UP_H - 242) / 2, 456, 242, C_NOTE, 4);
    lv_obj_set_style_text_align(up_text(note, 20, 24, 416, &lv_font_montserrat_20, C_NOTE_INK, title), LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *t = up_text(note, 20, 64, 416, &lv_font_montserrat_14, lv_color_hex(0x5E5747), text);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(t, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    return note;
}

#define RED lv_color_hex(0xB3231D)

void ui_delete_song(uint32_t id, void (*done)(uint32_t id))
{
    if (!library_has(id) || library_served(id)) return;       /* those aren't ours to delete */
    uint32_t songs;
    const uint32_t tapes = playlist_shared(TD_TAPE_DIR, "", &id, 1, &songs);
    char q[160], t[160], on[48] = "";
    s.what = (td_delete_t){ 0 };
    library_path(id, s.what.path);
    s.id = id;
    s.done = done;
    snprintf(q, sizeof q, "Delete %.120s?", library_title(id, LIB_ROOM));
    if (tapes) snprintf(on, sizeof on, " and off %u tape%s", (unsigned)tapes, tapes == 1 ? "" : "s");
    snprintf(t, sizeof t, "The song goes off the card%s.\nThere is no way to get it back.", on);
    lv_obj_t *note = question(q, t);
    answer(note, 24, 196, C_NOTE_INK, "KEEP IT", KEEP);
    answer(note, 236, 196, RED, "DELETE", DELETE);
}

void ui_delete_tape(const char *name)
{
    uint32_t *ids, songs;
    const uint32_t n = playlist_load(TD_TAPE_DIR, name, &ids);
    const uint32_t tapes = playlist_shared(TD_TAPE_DIR, name, ids, n, &songs);
    free(ids);
    char q[96], t[240];
    s.what = (td_delete_t){ .tape = true };
    snprintf(s.what.path, sizeof s.what.path, "%s", name);
    s.done = NULL;
    snprintf(q, sizeof q, "Delete %s?", name);
    int k = snprintf(t, sizeof t, n ? "You can delete only the tape and keep its songs in the library, or delete the %u song%s on it as well."
                                    : "None of its songs are in the library any more.", (unsigned)n, n == 1 ? "" : "s");
    if (tapes) snprintf(t + k, sizeof t - (size_t)k, "\n%u of them %s also on %u other tape%s, and would go there too.", (unsigned)songs, songs == 1 ? "is" : "are", (unsigned)tapes, tapes == 1 ? "" : "s");
    lv_obj_t *note = question(q, t);
    if (!n) {
        answer(note, 24, 196, C_NOTE_INK, "KEEP IT", KEEP);
        answer(note, 236, 196, RED, "DELETE", DELETE);
        return;
    }
    answer(note, 12, 112, C_NOTE_INK, "KEEP IT", KEEP);
    answer(note, 130, 146, RED, "ONLY THE TAPE", DELETE);
    answer(note, 282, 162, RED, "TAPE AND SONGS", WITH_SONGS);
}
