/* A volume for each speaker: remembered, the oldest forgotten, and written down only when it changed. */
#include "app/volume.h"
#include "nvs.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static uint8_t s_flash[1024];
static size_t s_len;
static int s_writes;
int nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n) { (void)h; CHECK(!strcmp(k, "volumes")); if (!s_len || *n < s_len) return -1; memcpy(v, s_flash, s_len); *n = s_len; return 0; }
int nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n) { (void)h; (void)k; CHECK(n <= sizeof s_flash); memcpy(s_flash, v, s_len = n); s_writes++; return 0; }

int main(int argc, char **argv)
{
    if (argc > 1) {                                                     /* the next power-on */
        FILE *f = fopen(argv[1], "rb"); CHECK(f); s_len = fread(s_flash, 1, sizeof s_flash, f); fclose(f);
        const vol_of_t o = { VOL_BT, { 9, 199 } }, h = { .kind = VOL_BOARD };
        CHECK(volume_get(&o) == 199 % 128 && volume_get(&h) == 5);
        puts("test_volume OK");
        return 0;
    }
    const vol_of_t here = { .kind = VOL_BOARD }, usb = { VOL_USB, { 1, 2, 3, 4 } }, bt = { VOL_BT, { 1, 2, 3, 4 } };
    CHECK(volume_get(&here) == 90 && volume_get(&bt) == 90 && volume_get(&usb) == 64);
    volume_set(&usb, 20); volume_set(&bt, 100);                          /* the same number, another kind */
    CHECK(volume_get(&usb) == 20 && volume_get(&bt) == 100 && volume_get(&here) == 90);
    volume_set(&here, 5);
    for (int i = 0; i < 200; i++) {                                     /* more than it holds; `here` is in use all the time */
        vol_of_t o = { VOL_BT, { 9, (uint8_t)i } };
        volume_set(&o, (uint8_t)(i % 128)); CHECK(volume_get(&o) == i % 128);
        volume_set(&here, (uint8_t)(i & 1 ? 5 : 6)); CHECK(volume_get(&here) == (i & 1 ? 5 : 6));
    }
    CHECK(volume_get(&usb) == 64);
    CHECK(!s_writes); volume_save(); volume_save(); CHECK(s_writes == 1);
    volume_set(&here, 5); volume_save(); CHECK(s_writes == 1);           /* nothing new */
    char cmd[1200], file[500];
    snprintf(file, sizeof file, "%s.nvs", argv[0]);
    FILE *f = fopen(file, "wb"); CHECK(f && fwrite(s_flash, 1, s_len, f) == s_len && !fclose(f));
    snprintf(cmd, sizeof cmd, "'%s' '%s'", argv[0], file);
    fflush(stdout);
    return system(cmd) ? 1 : 0;
}
