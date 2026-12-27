#pragma once
/* How wide the screens are. The boards' displays, and the Mac's window: 800. A phone's is longer: there it is set once, before
 * the first screen is made. The pages are laid out for 800; what more there is goes to the lists, the names and the meter. */
#ifdef TD_ANY_WIDTH
extern int ui_width;                         /* 800 … 1040, even */
#define UI_W ui_width
#else
#define UI_W 800
#endif
#define UI_MORE (UI_W - 800)

/* The search screen is upright, and the display is turned for it (board_display_turn). A phone's is higher */
#define UI_UP_W 480
#ifdef TD_ANY_WIDTH
extern int ui_tall;                          /* 800 … 1040, even */
#define UI_UP_H ui_tall
#else
#define UI_UP_H 800
#endif
