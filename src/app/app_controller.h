#pragma once
/* Routes buttons, touch keys and subsystem events to the deck state machine and UI. */
#include <stdbool.h>
void app_controller_init(void);
bool app_mix_in(void);                      /* the tape that is in is the mix from the library; from any task */
