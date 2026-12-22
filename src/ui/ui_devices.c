#include "ui/ui_devices.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "bt/bt_known.h"
#include <stdio.h>
#include <string.h>

#define C_NOTE     lv_color_hex(0xF7F1E1)      /* a paper note, as in the history */
#define C_NOTE_INK lv_color_hex(0x2B2A33)

static struct {
    lv_obj_t *over, *none;
    lv_obj_t *icon[UL_ROWS], *name[UL_ROWS], *what[UL_ROWS], *forget_l[UL_ROWS];
    up_list_t list;
    known_t   d[KNOWN_MAX];
    int       n;
    uint8_t   sure[6];                       /* forget this one? asked once */
    bool      asked;
} s;

static void fill(int r, uint32_t i)
{
    const known_t *k = &s.d[i];
    ui_label(s.icon[r], k->kind == KNOWN_PHONE ? LV_SYMBOL_CALL : LV_SYMBOL_VOLUME_MAX);
    ui_label(s.name[r], k->name[0] ? k->name : k->kind == KNOWN_PHONE ? "A phone" : "A speaker");
    ui_label(s.what[r], k->kind == KNOWN_PHONE ? "May be recorded" : "To play to");
    ui_label(s.forget_l[r], s.asked && !memcmp(s.sure, k->bda, 6) ? "SURE?" : "FORGET");
}

void ui_devices_refresh(void)
{
    if (!s.over) return;
    s.n = known_list(s.d);
    lv_obj_set_hidden(s.none, s.n > 0);
    up_list_set(&s.list, (uint32_t)s.n);
}

static void on_back(lv_event_t *e) { (void)e; lv_obj_delete_async(s.over); s.over = NULL; }

static void on_forget(lv_event_t *e)
{
    const uint32_t i = s.list.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i >= (uint32_t)s.n) return;
    if (s.asked && !memcmp(s.sure, s.d[i].bda, 6)) { s.asked = false; td_post(TD_EVT_UI_FORGET, s.sure, sizeof s.sure); return; }
    s.asked = true;
    memcpy(s.sure, s.d[i].bda, 6);
    up_list_set(&s.list, (uint32_t)s.n);
}

void ui_devices_open(lv_obj_t *screen)
{
    if (s.over) return;
    memset(&s, 0, sizeof s);
    s.over = up_box(screen, 0, 0, 800, 480, C_FACE, 0);
    lv_obj_set_clickable(s.over, true);                                 /* nothing gets through to what's behind */
    up_box(s.over, 0, 0, 800, 48, C_BAR, 0);
    up_button(s.over, 8, 8, 98, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    up_text(s.over, 124, 12, 0, &lv_font_montserrat_20, C_TEXT, "PHONES AND SPEAKERS");
    up_text(s.over, 24, 60, 752, &lv_font_montserrat_14, C_MUTED, "These connect by themselves. One you forget has to pair again. To add a phone, press REC.");
    s.none = up_text(s.over, 24, 104, 752, &lv_font_montserrat_20, C_TEXT, "None yet");
    up_list_init(&s.list, s.over, 8, 92, 784, 336, 56, fill);
    up_list_two(&s.list);
    for (int r = 0; r < UL_ROWS; r++) {
        lv_obj_t *p = s.list.row[r];
        s.icon[r] = up_text(p, 12, 14, 0, &lv_font_montserrat_20, C_AMBER, "");
        s.name[r] = up_text(p, 50, 4, 230, &lv_font_montserrat_20, C_TEXT, "");
        s.what[r] = up_text(p, 50, 29, 230, &lv_font_montserrat_14, C_MUTED, "");
        up_button(p, 291, 5, 92, 40, "FORGET", &s.forget_l[r], on_forget, (void *)(intptr_t)r);
    }
    ui_devices_refresh();
}

/* ---- the question about a new phone ---- */
static lv_obj_t *s_ask;
static uint8_t   s_who[6];

static void on_answer(lv_event_t *e)
{
    td_answer_t a = { .yes = lv_event_get_user_data(e) != NULL };
    memcpy(a.bda, s_who, 6);
    td_post(TD_EVT_UI_PHONE, &a, sizeof a);
    ui_devices_ask(NULL);
}

static void answer(lv_obj_t *note, int x, lv_color_t c, const char *t, void *yes)
{
    lv_obj_t *l, *b = up_button(note, x, 134, 178, 46, t, &l, on_answer, yes);
    lv_obj_set_style_bg_color(b, c, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_text_color(l, C_NOTE, 0);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
}

void ui_devices_ask(const td_peer_t *p)
{
    if (s_ask) { lv_obj_delete_async(s_ask); s_ask = NULL; }
    if (!p) return;
    memcpy(s_who, p->bda, 6);
    s_ask = up_box(lv_layer_top(), 0, 0, 800, 480, lv_color_black(), 0);
    lv_obj_move_to_index(s_ask, 0);                                     /* under the dark screen */
    lv_obj_set_style_bg_opa(s_ask, LV_OPA_60, 0);
    lv_obj_set_clickable(s_ask, true);
    lv_obj_t *note = up_box(s_ask, 190, 140, 420, 200, C_NOTE, 4);
    char b[96];
    snprintf(b, sizeof b, "Record from %.64s?", p->name[0] ? p->name : "this phone");
    lv_obj_set_style_text_align(up_text(note, 20, 26, 380, &lv_font_montserrat_20, C_NOTE_INK, b), LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *t = up_text(note, 20, 66, 380, &lv_font_montserrat_14, lv_color_hex(0x5E5747),
                          "If you allow it, it can connect by itself from now on,\nand its music starts the tape.");
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(t, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    answer(note, 24, lv_color_hex(0xB3231D), "NO", NULL);
    answer(note, 218, C_NOTE_INK, "ALLOW", (void *)1);
}
