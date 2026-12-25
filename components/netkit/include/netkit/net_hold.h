#pragma once
/*
 * Who needs the network. Hold a handle for as long as you do: the Wi-Fi tries to connect while anybody holds
 * one, keeps trying, and goes off when the last is let go. Nothing else switches it off, but the user.
 *
 * The callback says when the network becomes available, and when it no longer is or can't be had for now; it
 * goes on trying either way. It comes from the network's task: be quick, and don't wait there for a lock that
 * somebody may keep while letting go of a handle. Letting go, or taking another, is fine there. Once
 * net_release has returned, the callback isn't called again.
 */
#include <stdbool.h>
#include <stdint.h>

#define NET_HOLDS 10                        /* made once: nothing is allocated */

typedef struct net_hold net_hold_t;
typedef void (*net_cb_t)(bool available, void *arg);

net_hold_t *net_acquire(net_cb_t cb, void *arg);        /* NULL: all in use. cb may be NULL */
net_hold_t *net_acquire_list(net_cb_t cb, void *arg);   /* the same, and it looks around even if no network is saved */
void        net_release(net_hold_t *h);                 /* NULL is fine */

bool        net_wanted_by_others(const net_hold_t *h);  /* than this one; NULL: anybody */

/* ---- for the network's task ---- */
typedef struct { bool need, look; uint32_t seen; } net_wanted_t;
typedef enum { NET_NO, NET_PERHAPS, NET_YES } net_avail_t;
net_wanted_t net_wanted(void);
void net_tell(net_wanted_t as_of, net_avail_t a);       /* those who came after as_of aren't told: it isn't about them yet */
void net_holds_changed(void);                           /* the network's task has to look again; it brings this along */
