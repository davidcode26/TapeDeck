#pragma once
/* The part of the radio-sharing calls that src/bt/bt_source.c uses. */
enum { ESP_COEX_PREFER_WIFI, ESP_COEX_PREFER_BT, ESP_COEX_PREFER_BALANCE };
#define esp_coex_preference_set(p) ((void)(p), 0)
