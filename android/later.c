/* What the app doesn't have yet (docs/ANDROID.md, 7): each function here goes when the step that is named with it brings the real one. */
#include "chip.h"
#include "mac.h"
#include "net/near.h"

/* ---- step 7: boards nearby, over Bluetooth ---- */
bool near_board(void) { return false; }
void near_keep(void) {}
bool near_due(void) { return false; }
void near_pair(bool on) { (void)on; }
int  near_pair_s(void) { return 0; }
void near_pair_code(char out[SHARE_CODE]) { out[0] = 0; }
int  near_boards(void) { return 0; }
void near_look(bool on) { (void)on; }
near_state_t near_state(void) { return NEAR_NO_BLUETOOTH; }
void near_add(const char *code) { (void)code; }
bool near_there(const char *name) { (void)name; return false; }
bool near_wake(const char *name, wake_ask_t what, uint8_t minutes, bool (*go_on)(void *), void *arg) { (void)name; (void)what; (void)minutes; (void)go_on; (void)arg; return false; }
void near_ask(wake_ask_t what, uint8_t minutes, bool only, void (*then)(bool yes)) { (void)what; (void)minutes; (void)only; if (then) then(false); }
