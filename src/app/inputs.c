#include "app/inputs.h"
#include "audio/usb_mic.h"
#include "nvs.h"
#include <string.h>

#define KEPT 6
typedef struct {
    uint16_t vid, pid;
    uint8_t  channels, linked;
    uint32_t picked, set;                        /* set: the gains that were ever moved; others stay the device's business */
    int8_t   gain[USB_INPUTS];
} kept_t;

static kept_t s_kept[KEPT];                      /* the last used first */
static bool s_loaded;

static void load(void)
{
    if (s_loaded) return;
    s_loaded = true;
    nvs_handle_t h;
    size_t len = sizeof s_kept;
    if (nvs_open("deck", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "inputs", s_kept, &len) != ESP_OK || len != sizeof s_kept) memset(s_kept, 0, sizeof s_kept);
    nvs_close(h);
}

static void save(void)
{
    nvs_handle_t h;
    if (nvs_open("deck", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "inputs", s_kept, sizeof s_kept);
    nvs_commit(h);
    nvs_close(h);
}

/* the entry of what is plugged in, moved to the front; made if it's new and `make` */
static kept_t *entry(const usb_inputs_t *in, bool make)
{
    load();
    int i = 0;
    while (i < KEPT && !(s_kept[i].channels == in->channels && s_kept[i].vid == in->vid && s_kept[i].pid == in->pid)) i++;
    if (i == KEPT && !make) return NULL;
    kept_t k = i < KEPT ? s_kept[i] : (kept_t){ .vid = in->vid, .pid = in->pid, .channels = in->channels };
    memmove(s_kept + 1, s_kept, sizeof *s_kept * (size_t)(i < KEPT ? i : KEPT - 1));
    s_kept[0] = k;
    return &s_kept[0];
}

void inputs_plugged(void)
{
    usb_inputs_t in;
    usb_mic_inputs(&in);
    if (!in.channels) return;
    const kept_t *k = entry(&in, false);
    if (!k) return;
    usb_mic_link(false);                         /* each gets its own back first */
    for (int c = 0; c < in.channels; c++) if (k->set >> c & 1) usb_mic_input_gain(c, k->gain[c]);
    if (k->linked) usb_mic_link(true);
    usb_mic_pick(k->picked);
}

bool inputs_change(const td_input_change_t *c)
{
    usb_inputs_t in;
    usb_mic_inputs(&in);
    if (!in.channels) return false;
    const uint32_t was = in.picked;
    uint32_t moved = 0;
    switch (c->what) {
    case TD_INPUT_GAIN:
        usb_mic_input_gain(c->ch, (int)c->value);
        moved = in.linked ? UINT32_MAX : 1u << c->ch;
        break;
    case TD_INPUT_LINK:
        usb_mic_link(c->value);
        if (c->value) moved = UINT32_MAX;
        break;
    case TD_INPUT_PICK:
        usb_mic_pick((uint32_t)c->value);
        break;
    }
    usb_mic_inputs(&in);
    kept_t *k = entry(&in, true);
    k->set |= moved;
    k->linked = in.linked;
    k->picked = in.picked;
    memcpy(k->gain, in.gain, sizeof k->gain);
    if (c->done) save();
    return in.picked != was;
}
