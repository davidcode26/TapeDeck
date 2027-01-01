#pragma once
/* Files and folders that a browser sends to the page of board/headless.c: they go to the folder of the songs with their folders, and the
 * library takes them in when the last one is there */
#ifdef TD_HEADLESS
#include "esp_http_server.h"
esp_err_t web_have(httpd_req_t *r);         /* POST /have  "<size>\n<path>"  -> send, have (it is there already), no (nothing for the library), full */
esp_err_t web_put(httpd_req_t *r);          /* POST /put   "<path>\n" and the file -> ok, have, no, full, bad; 503: another one is on its way */
bool      web_putting(void);                   /* a file is on its way here */
void      web_put_turn(void);               /* now and then, in LVGL's task */
#endif
