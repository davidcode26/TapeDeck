#include "app/rec_lamp.h"
#include "board/board.h"
#include "esp_log.h"

static bool s_ready;
static int s_state = -1;

void rec_lamp_init(void)
{
    s_ready = board_rec_led_init() == ESP_OK;
    if (!s_ready) ESP_LOGW("lamp", "no REC LED");
}

static bool s_blue;
void rec_lamp_blue(bool blue) { s_blue = blue; }

void rec_lamp_set(bool on)
{
    const int to = on ? 1 + s_blue : 0;
    if (!s_ready || s_state == to) return;
    s_state = to;
    board_rec_led_blue(s_blue);
    board_rec_led_set(on);
}
