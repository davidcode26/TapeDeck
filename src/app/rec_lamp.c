#include "app/rec_lamp.h"
#include "bsp/esp-bsp.h"
#include "led_indicator.h"
#include "esp_log.h"

static led_indicator_handle_t s_led;
static int s_state = -1;

void rec_lamp_init(void)
{
    led_indicator_handle_t leds[BSP_LED_NUM];
    int n = 0;
    if (bsp_led_indicator_create(leds, &n, BSP_LED_NUM) != ESP_OK || n < 1) {
        ESP_LOGW("lamp", "no RGB LED");
        return;
    }
    s_led = leds[0];
    led_indicator_set_rgb(s_led, 0x7FFF2A1E);       /* all LEDs (index 127), REC red #FF2A1E */
    led_indicator_set_on_off(s_led, false);
}

void rec_lamp_set(bool on)
{
    if (!s_led || s_state == (int)on) return;
    s_state = on;
    if (on) led_indicator_set_rgb(s_led, 0x7FFF2A1E);
    led_indicator_set_on_off(s_led, on);
}
