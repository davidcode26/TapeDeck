#pragma once
/* Holds the network for the clock, now and then: a few seconds once a day. If the time can't be had within a
 * minute, or the screen is dark, it tries again half an hour later. Whenever the network is up for something
 * else the time comes along by itself. */
void net_clock_init(void);
void net_clock_now(void);                   /* set by hand: the time zone can be worked out */
void net_clock_heard(void);                 /* the time has come (as TD_EVT_UTC) */
