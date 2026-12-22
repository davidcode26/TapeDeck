#pragma once
/*
 * The gains, the link and the choice of inputs of USB microphones and interfaces, remembered for the last
 * few by vendor and product number. Called from the event loop only.
 */
#include <stdbool.h>
#include "app/app_events.h"

void inputs_plugged(void);                       /* a USB microphone is ready: set it up as it was last time */
bool inputs_change(const td_input_change_t *c);  /* true: other inputs are to be recorded, so start listening again */
