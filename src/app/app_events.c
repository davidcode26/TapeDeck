#include "app/app_events.h"
#include "freertos/FreeRTOS.h"

ESP_EVENT_DEFINE_BASE(TAPEDECK_EVENT);

static esp_event_loop_handle_t s_loop;

esp_err_t td_events_init(void)
{
    if (s_loop) return ESP_OK;
    esp_event_loop_args_t args = {
        .queue_size = 32,
        .task_name = "td_evt",
        .task_priority = 5,
        .task_stack_size = 12288,                            /* 8192 ran over when a recorded song was put in the library: its names are looked up, which can mean mending a table, and that opens files */
        .task_core_id = 0,
    };
    return esp_event_loop_create(&args, &s_loop);
}

esp_err_t td_post(td_event_id_t id, const void *data, size_t len)
{
    if (!s_loop) return ESP_ERR_INVALID_STATE;
    return esp_event_post_to(s_loop, TAPEDECK_EVENT, id, data, len, pdMS_TO_TICKS(20));
}

esp_err_t td_subscribe(int32_t id, esp_event_handler_t handler, void *arg)
{
    return esp_event_handler_register_with(s_loop, TAPEDECK_EVENT, id, handler, arg);
}

void td_key(td_key_t key, bool long_press)
{
    td_key_event_t k = { .key = key, .long_press = long_press };
    td_post(TD_EVT_KEY, &k, sizeof k);
}

void td_wind(int dir)
{
    const int8_t d = (int8_t)dir;
    td_post(TD_EVT_WIND, &d, sizeof d);
}
