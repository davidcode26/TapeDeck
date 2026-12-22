#include "app/volume.h"
#include "nvs.h"
#include <stdbool.h>
#include <string.h>

#define KEPT 16
typedef struct { vol_of_t of; uint8_t v; } kept_t;

static kept_t s_kept[KEPT];                             /* the last changed first */
static bool s_loaded, s_dirty;

static int find(const vol_of_t *of)
{
    if (!s_loaded) {
        s_loaded = true;
        nvs_handle_t h;
        size_t len = sizeof s_kept;
        if (nvs_open("deck", NVS_READONLY, &h) == ESP_OK) {
            if (nvs_get_blob(h, "volumes", s_kept, &len) != ESP_OK || len != sizeof s_kept) memset(s_kept, 0, sizeof s_kept);
            nvs_close(h);
        }
    }
    int i = 0;
    while (i < KEPT && memcmp(&s_kept[i].of, of, sizeof *of)) i++;
    return i;
}

uint8_t volume_get(const vol_of_t *of)
{
    const int i = find(of);
    if (i < KEPT) return s_kept[i].v > 127 ? 127 : s_kept[i].v;
    return of->kind == VOL_USB ? 64 : 90;               /* a USB one may be headphones */
}

void volume_set(const vol_of_t *of, uint8_t v)
{
    const int i = find(of);
    if (i < KEPT && s_kept[i].v == v) return;
    memmove(s_kept + 1, s_kept, sizeof *s_kept * (size_t)(i < KEPT ? i : KEPT - 1));
    s_kept[0] = (kept_t){ *of, v };
    s_dirty = true;
}

void volume_save(void)
{
    nvs_handle_t h;
    if (!s_dirty || nvs_open("deck", NVS_READWRITE, &h) != ESP_OK) return;
    s_dirty = nvs_set_blob(h, "volumes", s_kept, sizeof s_kept) != ESP_OK || nvs_commit(h) != ESP_OK;
    nvs_close(h);
}
