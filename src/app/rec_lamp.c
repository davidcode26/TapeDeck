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

void rec_lamp_set(bool on)
{
    if (!s_ready || s_state == (int)on) return;
    s_state = on;
    board_rec_led_set(on);
}
