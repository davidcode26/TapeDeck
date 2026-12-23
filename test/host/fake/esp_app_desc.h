#pragma once
/* what the settings say about this build */
typedef struct { char version[32], time[16], date[16]; } esp_app_desc_t;
const esp_app_desc_t *esp_app_get_description(void);
