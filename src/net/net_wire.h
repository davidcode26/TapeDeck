#pragma once
/*
 * The network cable, on the one board that has a socket for it: the Function-CoreBoard-1. net_wifi.c starts it before the Wi-Fi and
 * is told here whether it is in. While it is, the Wi-Fi is off (nb_wire in netkit/net_brain.h).
 */
#include <stdbool.h>
#include <stdint.h>

typedef void (*wire_cb_t)(bool in, uint32_t ip);    /* ip: as esp_ip4_addr_t has it; 0: none yet. Runs on the events' task, whose stack is small */

/* The network stack and the default event loop have to be there. Takes up to 7 s: until the other end has answered, or it is clear that
 * there is none. So whoever comes back from here knows whether the cable is in */
void net_wire_start(wire_cb_t cb);
