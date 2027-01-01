/* Joining a group by its QR code: as the camera sees it (java/tapedeck/Scan.java), or as a link, which is how the phone's own camera app reads it.
 * Such a link may be on any web page, too, so there the user is asked first (Deck.java). As mac/scan.m and ios/main.m do it. */
#include "android.h"
#include "chip.h"
#include "mac.h"
#include "qr.h"
#include "app/app_events.h"
#include "net/group.h"
#include "net/near.h"
#include "ui/ui.h"

static _Atomic bool s_can;
bool group_can_scan(void) { return s_can; }
void group_scan(void) { and_call("scan", 0); }

JNIEXPORT void JNICALL Java_tapedeck_Deck_sees(JNIEnv *e, jclass c, jboolean yes) { (void)e; (void)c; s_can = yes; }
JNIEXPORT jboolean JNICALL Java_tapedeck_Scan_look(JNIEnv *e, jclass c, jobject gray, jint w, jint h, jint stride)
{
    (void)c;
    char t[200], tidy[SHARE_CODE];
    uint8_t key[SEAL_KEY], *work = malloc((size_t)w * (size_t)h);
    uint32_t *sums = malloc((size_t)(w + 1) * (size_t)(h + 1) * sizeof *sums);
    const uint8_t *g = (*e)->GetDirectBufferAddress(e, gray);
    const bool there = g && work && sums && qr_read(g, w, h, stride, work, sums, t, sizeof t);
    free(work);
    free(sums);
    if (!there) return false;
    if (!strncmp(t, BOARD_QR, strlen(BOARD_QR))) { ui_flash("A board can't be added from an Android phone yet: an iPhone or a Mac can"); return true; }
    if (strncmp(t, GROUP_QR, strlen(GROUP_QR)) || !share_code_read(t + strlen(GROUP_QR), key, tidy)) return false;      /* some other code */
    td_post(TD_EVT_UI_GROUP, tidy, strlen(tidy) + 1);
    return true;
}

/* A link: the code to ask about, as it is written properly. NULL: nothing to ask; the user may have been told something */
JNIEXPORT jstring JNICALL Java_tapedeck_Deck_invited(JNIEnv *e, jclass c, jstring link)
{
    (void)c;
    char tidy[SHARE_CODE] = "";
    uint8_t key[SEAL_KEY];
    const char *t = (*e)->GetStringUTFChars(e, link, NULL);
    const bool board = t && !strncmp(t, BOARD_QR, strlen(BOARD_QR)), good = t && !strncmp(t, GROUP_QR, strlen(GROUP_QR)) && share_code_read(t + strlen(GROUP_QR), key, tidy);
    if (t) (*e)->ReleaseStringUTFChars(e, link, t);
    if (board) ui_flash("A board can't be added from an Android phone yet: an iPhone or a Mac can");
    if (!good) return NULL;
    group_info_t g;
    group_info(&g);
    if (!strcmp(tidy, g.code)) { ui_flash("This phone is in that group already"); return NULL; }
    return (*e)->NewStringUTF(e, tidy);
}
JNIEXPORT jboolean JNICALL Java_tapedeck_Deck_grouped(JNIEnv *e, jclass c) { (void)e; (void)c; group_info_t g; group_info(&g); return g.state != GROUP_NONE; }
JNIEXPORT void JNICALL Java_tapedeck_Deck_join(JNIEnv *e, jclass c, jstring code)
{
    (void)c;
    const char *t = (*e)->GetStringUTFChars(e, code, NULL);
    if (!t) return;
    td_post(TD_EVT_UI_GROUP, t, strlen(t) + 1);
    (*e)->ReleaseStringUTFChars(e, code, t);
}
JNIEXPORT jboolean JNICALL Java_tapedeck_Deck_runs(JNIEnv *e, jclass c) { (void)e; (void)c; return mac_ready; }
