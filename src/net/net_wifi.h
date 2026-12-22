#pragma once
/*
 * The deck on a Wi-Fi network. Off unless it is switched on (settings), and then connected only while
 * somebody holds it (net_hold.h). A task does the work; net_brain.h decides what. The saved networks are in
 * the deck's flash (NVS), passwords included and not encrypted.
 *
 * Changes are announced as TD_EVT_WIFI, the time from the internet as TD_EVT_UTC.
 */
#include "net/net_brain.h"
#include "net/net_hold.h"

typedef struct {
    net_state_t   state;
    bool          on, asked;                /* asked: JOINING because the user picked it */
    char          ssid[NET_SSID];           /* JOINING, ONLINE */
    char          ip[16];                   /* ONLINE */
    net_trouble_t trouble;
    char          trouble_with[NET_SSID];
    int           n;
    net_t         net[NET_LIST];
} net_info_t;

void net_init(void);
void net_info(net_info_t *out);
bool net_on(void);
bool net_known(void);                       /* is any network saved? */
void net_switch(bool on);
void net_join(const char *ssid, const char *pass, bool hidden);     /* pass "" for a saved one: the saved password */
void net_forget(const char *ssid);
