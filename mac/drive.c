/* The app's side of drive/service.c */
#include "mac.h"
#include <string.h>
#include <unistd.h>
#include <xpc/xpc.h>

static xpc_connection_t peer(void)
{
    static xpc_connection_t c;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        c = xpc_connection_create("local.tapedeck.mac.drive", NULL);
        xpc_connection_set_event_handler(c, ^(xpc_object_t m) {
            if (xpc_get_type(m) == XPC_TYPE_DICTIONARY ? xpc_dictionary_get_bool(m, "gone") : mac_card_live()) mac_card_gone();      /* without the service macOS may mount it */
        });
        xpc_connection_resume(c);
    });
    return c;
}
static xpc_object_t ask(const char *what, const char *drive)
{
    xpc_object_t q = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_string(q, "do", what);
    if (drive) xpc_dictionary_set_string(q, "drive", drive);
    xpc_object_t r = xpc_connection_send_message_with_reply_sync(peer(), q);
    xpc_release(q);
    if (xpc_get_type(r) == XPC_TYPE_DICTIONARY) return r;
    xpc_release(r);
    return NULL;
}
int mac_drives(mac_drive_t *out, int cap)
{
    xpc_object_t r = ask("list", NULL), a = r ? xpc_dictionary_get_value(r, "drives") : NULL;
    int n = 0;
    for (size_t i = 0; a && i < xpc_array_get_count(a) && n < cap; i++) {
        xpc_object_t d = xpc_array_get_value(a, i);
        mac_drive_t *v = &out[n++];
        strlcpy(v->bsd, xpc_dictionary_get_string(d, "drive"), sizeof v->bsd);
        strlcpy(v->name, xpc_dictionary_get_string(d, "name"), sizeof v->name);
        strlcpy(v->uuid, xpc_dictionary_get_string(d, "uuid"), sizeof v->uuid);
        v->size = xpc_dictionary_get_uint64(d, "size");
        v->fits = xpc_dictionary_get_bool(d, "fits");
    }
    if (r) xpc_release(r);
    return n;
}
int mac_drive_open(const char *bsd, uint64_t *size, uint32_t *sector, char error[16])
{
    xpc_object_t r = ask("open", bsd);
    const char *e = r ? xpc_dictionary_get_string(r, "error") : "other";
    const int fd = e ? -1 : xpc_dictionary_dup_fd(r, "fd");
    strlcpy(error, e ? e : "other", 16);
    if (fd >= 0) { *size = xpc_dictionary_get_uint64(r, "size"); *sector = (uint32_t)xpc_dictionary_get_uint64(r, "sector"); }
    if (r) xpc_release(r);
    return fd;
}
bool mac_drive_flush(void) { xpc_object_t r = ask("flush", NULL); const bool ok = r && xpc_dictionary_get_bool(r, "ok"); if (r) xpc_release(r); return ok; }
void mac_drive_close(void) { xpc_object_t r = ask("close", NULL); if (r) xpc_release(r); }
