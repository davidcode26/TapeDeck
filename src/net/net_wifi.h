#pragma once
/*
 * The deck on a Wi-Fi network, as its switch in the settings says (net_mode_t): never, only while somebody holds it (net_hold.h), or always. A task does the work; net_brain.h decides what. The saved networks are in
 * the deck's flash (NVS), passwords included and not encrypted. In the apps it is always on (TD_NET), and has no page.
 *
 * A board with a socket for a network cable (net_wire.h) has no Wi-Fi while one is in, and is online through that, also with the Wi-Fi
 * switched off or none saved: then net_on() and net_known() say yes. Once the cable is out, the Wi-Fi comes back.
 *
 * Changes are announced as TD_EVT_WIFI, the time from the internet as TD_EVT_UTC.
 */
#include "netkit/net_brain.h"
#include "netkit/net_hold.h"

/* As saved: 0 and 1 were "off" and "on" before there was a third.
 * PROHIBIT  never, whoever asks for it, here or over Bluetooth
 * ALLOW     while something on the deck needs it, or another device has asked for it over Bluetooth
 * ALWAYS    the deck keeps it on by itself, so nobody has to ask. Where it can join no saved network it makes one itself: the group's,
 *           or without a group an open one. A board without a screen (TD_HEADLESS) is always like this, whatever was saved
 * The cable comes before all of them: while it is in there is no Wi-Fi. */
typedef enum { NET_PROHIBIT, NET_ALLOW, NET_ALWAYS } net_mode_t;

typedef struct {
    net_state_t   state;                    /* wired: ONLINE, or LOOKING until it has an address there */
    bool          wired;                    /* the cable is in; the Wi-Fi is off */
    net_mode_t    mode;                     /* the Wi-Fi's switch */
    bool          asked;                    /* JOINING because the user picked it */
    char          ssid[NET_SSID];           /* JOINING, ONLINE */
    char          ip[16];                   /* ONLINE */
    net_trouble_t trouble;
    char          trouble_with[NET_SSID];
    bool          own;                      /* ONLINE: it is a network itself */
    uint8_t       guests;                   /* and so many are on it */
    int           n;
    net_t         net[NET_LIST];
} net_info_t;

void net_init(void);
/* The radio naps between the network's calls, which saves current and has everything that is sent to the deck wait, 0.1 s and more. Whoever
 * needs it at once holds it awake; without anybody it naps. Only on a board without a screen (TD_HEADLESS), whose touches come that way,
 * and never beside Bluetooth, which needs the naps: that is told before it comes and after it went */
void net_quick(bool on);                    /* one more, one less */
void net_quick_for(uint32_t ms);            /* from now on for so long */
void net_quick_turn(void);                  /* now and then: that time may be over */
void net_beside_bt(bool bt);
void net_info(net_info_t *out);
bool net_on(void);                          /* it may be on a network: the Wi-Fi isn't prohibited, or the cable is in */
bool net_known(void);                       /* is any network saved? Or the cable in */
void net_switch(net_mode_t to);
void net_join(const char *ssid, const char *pass, bool hidden);     /* pass "" for a saved one: the saved password */
void net_forget(const char *ssid);
void net_forget_all(void);                  /* every saved one */
/* ---- its own network (net_brain.h), of the boards only ---- */
void net_group(const char *ssid, const char *pass);                 /* what the group's is called; NULL: no group */
void net_own(bool on, bool by_hand);        /* by_hand: with ALWAYS it stays until it is stopped here, also with nobody on it. Otherwise it ends after 10 minutes of that */
bool net_wired(void);                        /* the cable is in */
bool net_is_on(bool *own);                  /* on a network, or one itself */
#define NET_QR 180
bool net_qr(char out[NET_QR], char ssid[NET_SSID]);                  /* of the network it is on, for a phone's camera; with its password. false: on none, or not known */
