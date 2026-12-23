/* Opens a drive or card in the Mac for the deck's own FAT driver. The app is sandboxed and can't, so this small service of its is not.
 * It has no rights of an administrator either: macOS's authopen asks for the password, opens the one drive and hands it over.
 * Only drives that can be taken out are offered, and none that holds a Mac's own file system: no system disk, no Time Machine.
 * While the deck has a drive, macOS doesn't mount it: both would write on it. */
#include <DiskArbitration/DiskArbitration.h>
#include <IOKit/IOBSD.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/storage/IOMedia.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/disk.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <xpc/xpc.h>

typedef struct { char bsd[32], name[128], uuid[64]; uint64_t size; bool fits; } drive_t;
static DASessionRef s_da;
static dispatch_queue_t s_work;                         /* requests, one at a time. DiskArbitration answers on another */
static char s_held[32];                                 /* under s_lock */
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static int s_fd = -1;
static xpc_connection_t s_peer;

static bool text(CFDictionaryRef d, CFStringRef key, char *out, size_t cap)
{
    CFTypeRef v = CFDictionaryGetValue(d, key);
    out[0] = 0;
    return v && CFGetTypeID(v) == CFStringGetTypeID() && CFStringGetCString(v, out, (CFIndex)cap, kCFStringEncodingUTF8) && out[0];
}
static bool yes(CFDictionaryRef d, CFStringRef key) { CFTypeRef v = CFDictionaryGetValue(d, key); return v && CFGetTypeID(v) == CFBooleanGetTypeID() && CFBooleanGetValue(v); }

static bool macs_own(const char *content)
{
    static const char *const own[] = { "Apple_", "7C3457EF", "EF57347C", "48465300", "53746F72", "52414944", "426F6F74", "69646961", "52637672" };
    for (size_t i = 0; i < sizeof own / sizeof *own; i++) if (!strncasecmp(content, own[i], strlen(own[i]))) return strcasecmp(content, "Apple_partition_scheme") != 0;
    return false;
}
static CFDictionaryRef about(const char *bsd)
{
    DADiskRef k = DADiskCreateFromBSDName(NULL, s_da, bsd);
    CFDictionaryRef d = k ? DADiskCopyDescription(k) : NULL;
    if (k) CFRelease(k);
    return d;
}
static int list(drive_t *out, int cap)
{
    static struct { char bsd[32]; bool whole; } m[256];
    int n = 0, k = 0;
    io_iterator_t it;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching(kIOMediaClass), &it)) return 0;
    for (io_object_t o; (o = IOIteratorNext(it)); IOObjectRelease(o)) {
        CFTypeRef b = IORegistryEntryCreateCFProperty(o, CFSTR(kIOBSDNameKey), NULL, 0), w = IORegistryEntryCreateCFProperty(o, CFSTR(kIOMediaWholeKey), NULL, 0);
        if (n < 256 && b && CFStringGetCString(b, m[n].bsd, 32, kCFStringEncodingUTF8)) { m[n].whole = w && CFBooleanGetValue(w); n++; }
        if (b) CFRelease(b);
        if (w) CFRelease(w);
    }
    IOObjectRelease(it);
    for (int i = 0; i < n && k < cap; i++) {
        if (!m[i].whole) continue;
        CFDictionaryRef d = about(m[i].bsd);
        if (!d) continue;
        drive_t v = { 0 };
        char s[128];
        bool ok = yes(d, kDADiskDescriptionMediaWritableKey) && (!yes(d, kDADiskDescriptionDeviceInternalKey) || yes(d, kDADiskDescriptionMediaRemovableKey));
        if (text(d, kDADiskDescriptionMediaContentKey, s, sizeof s) && macs_own(s)) ok = false;
        CFNumberRef z = CFDictionaryGetValue(d, kDADiskDescriptionMediaSizeKey);
        if (!z || !CFNumberGetValue(z, kCFNumberSInt64Type, &v.size) || !v.size) ok = false;
        strlcpy(v.bsd, m[i].bsd, sizeof v.bsd);
        text(d, kDADiskDescriptionMediaNameKey, v.name, sizeof v.name);
        for (int j = 0; j < n && ok; j++) {             /* its parts, or itself if it has none */
            const size_t l = strlen(m[i].bsd);
            if (j != i && (strncmp(m[j].bsd, m[i].bsd, l) || m[j].bsd[l] != 's')) continue;
            CFDictionaryRef p = about(m[j].bsd);
            if (!p) continue;
            if (text(p, kDADiskDescriptionMediaContentKey, s, sizeof s) && macs_own(s)) ok = false;
            CFUUIDRef u = CFDictionaryGetValue(p, kDADiskDescriptionVolumeUUIDKey);
            if (text(p, kDADiskDescriptionVolumeKindKey, s, sizeof s) && (!strcmp(s, "exfat") || !strcmp(s, "msdos")) && strcmp(v.uuid, "") == 0) {
                char label[128];
                CFStringRef t = u ? CFUUIDCreateString(NULL, u) : NULL;
                if (text(p, kDADiskDescriptionVolumeNameKey, label, sizeof label) && strcmp(label, "EFI")) { strlcpy(v.name, label, sizeof v.name); v.fits = true; }
                else if (label[0] == 0) v.fits = true;
                if (t && v.fits) CFStringGetCString(t, v.uuid, sizeof v.uuid, kCFStringEncodingUTF8);
                if (t) CFRelease(t);
            }
            CFRelease(p);
        }
        CFRelease(d);
        if (ok) out[k++] = v;
    }
    return k;
}

static void done(DADiskRef d, DADissenterRef no, void *ctx) { (void)d; void **c = ctx; if (no) *(DAReturn *)c[1] = DADissenterGetStatus(no); dispatch_semaphore_signal(c[0]); }
static bool mounted(const char *bsd, bool in)           /* all of the drive */
{
    DADiskRef k = DADiskCreateFromBSDName(NULL, s_da, bsd);
    if (!k) return false;
    DAReturn r = 0;
    void *ctx[2] = { dispatch_semaphore_create(0), &r };
    if (in) DADiskMount(k, NULL, kDADiskMountOptionWhole, done, ctx);
    else DADiskUnmount(k, kDADiskUnmountOptionWhole, done, ctx);
    dispatch_semaphore_wait(ctx[0], DISPATCH_TIME_FOREVER);
    dispatch_release(ctx[0]);
    CFRelease(k);
    return !r;
}

/* macOS asks for the password. *why: what authopen says if it doesn't open it */
static int with_password(const char *path, char *why, size_t cap)
{
    int s[2], e[2], fd = -1, st = 0;
    pid_t pid;
    why[0] = 0;
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, s)) return -1;
    if (pipe(e)) { close(s[0]); close(s[1]); return -1; }
    posix_spawn_file_actions_t a;
    posix_spawn_file_actions_init(&a);
    posix_spawn_file_actions_adddup2(&a, s[1], 1);
    posix_spawn_file_actions_adddup2(&a, e[1], 2);
    for (int i = 0; i < 2; i++) { posix_spawn_file_actions_addclose(&a, s[i]); posix_spawn_file_actions_addclose(&a, e[i]); }
    char how[8];
    snprintf(how, sizeof how, "%d", O_RDWR);
    char *const argv[] = { "/usr/libexec/authopen", "-stdoutpipe", "-o", how, (char *)path, NULL }, *const env[] = { NULL };
    const int r = posix_spawn(&pid, argv[0], &a, NULL, argv, env);
    posix_spawn_file_actions_destroy(&a);
    close(s[1]);
    close(e[1]);
    if (!r) {
        char b[64], c[CMSG_SPACE(sizeof(int))];
        struct iovec v = { b, sizeof b };
        struct msghdr m = { .msg_iov = &v, .msg_iovlen = 1, .msg_control = c, .msg_controllen = sizeof c };
        ssize_t n;
        while ((n = recvmsg(s[0], &m, 0)) < 0 && errno == EINTR) { }
        const struct cmsghdr *h = n >= 0 ? CMSG_FIRSTHDR(&m) : NULL;
        if (h && h->cmsg_level == SOL_SOCKET && h->cmsg_type == SCM_RIGHTS) memcpy(&fd, CMSG_DATA(h), sizeof fd);
        size_t k = 0;
        for (ssize_t g; k + 1 < cap && (g = read(e[0], why + k, cap - 1 - k)) > 0;) k += (size_t)g;
        why[k] = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
    }
    close(s[0]);
    close(e[0]);
    if (fd < 0) fprintf(stderr, "authopen: status %d, %s\n", st, why);
    return fd;
}

static void let_go(void)
{
    char was[32];
    if (s_fd >= 0) { ioctl(s_fd, DKIOCSYNCHRONIZECACHE); close(s_fd); s_fd = -1; }
    pthread_mutex_lock(&s_lock);
    strlcpy(was, s_held, sizeof was);
    s_held[0] = 0;
    pthread_mutex_unlock(&s_lock);
    if (was[0]) { mounted(was, true); xpc_transaction_end(); }
}

static void take(const char *bsd, xpc_object_t reply)
{
    static drive_t all[32];
    const drive_t *v = NULL;
    const int n = list(all, 32);
    for (int i = 0; i < n; i++) if (!strcmp(all[i].bsd, bsd)) v = &all[i];
    if (!v) { xpc_dictionary_set_string(reply, "error", "gone"); return; }
    let_go();
    if (!mounted(bsd, false)) { xpc_dictionary_set_string(reply, "error", "busy"); return; }
    pthread_mutex_lock(&s_lock);
    strlcpy(s_held, bsd, sizeof s_held);
    pthread_mutex_unlock(&s_lock);
    xpc_transaction_begin();
    char path[48], why[400] = "";
    snprintf(path, sizeof path, "/dev/r%s", bsd);
    int fd = open(path, O_RDWR | O_CLOEXEC), e = errno;
    if (fd < 0 && (e == EACCES || e == EPERM)) fd = with_password(path, why, sizeof why);
    uint32_t ss = 0;
    uint64_t sectors = 0;
    if (fd >= 0 && (ioctl(fd, DKIOCGETBLOCKSIZE, &ss) || ioctl(fd, DKIOCGETBLOCKCOUNT, &sectors))) { snprintf(why, sizeof why, "%s", strerror(errno)); close(fd); fd = -1; }
    if (fd < 0) {
        let_go();
        /* the password was right and macOS still said no: that is its privacy setting */
        xpc_dictionary_set_string(reply, "error", strstr(why, "not permitted") ? "blocked" : why[0] && !strcasestr(why, "cancel") ? "other" : "cancelled");
        xpc_dictionary_set_string(reply, "why", why);
        return;
    }
    s_fd = fd;
    xpc_dictionary_set_fd(reply, "fd", fd);
    xpc_dictionary_set_uint64(reply, "size", sectors * ss);
    xpc_dictionary_set_uint64(reply, "sector", ss);
}

static void asked(xpc_connection_t peer, xpc_object_t q)
{
    xpc_object_t reply = xpc_dictionary_create_reply(q);
    if (!reply) return;
    const char *what = xpc_dictionary_get_string(q, "do"), *bsd = xpc_dictionary_get_string(q, "drive");
    if (what && !strcmp(what, "list")) {
        static drive_t all[32];
        const int n = list(all, 32);
        xpc_object_t a = xpc_array_create(NULL, 0);
        for (int i = 0; i < n; i++) {
            xpc_object_t d = xpc_dictionary_create(NULL, NULL, 0);
            xpc_dictionary_set_string(d, "drive", all[i].bsd);
            xpc_dictionary_set_string(d, "name", all[i].name);
            xpc_dictionary_set_string(d, "uuid", all[i].uuid);
            xpc_dictionary_set_uint64(d, "size", all[i].size);
            xpc_dictionary_set_bool(d, "fits", all[i].fits);
            xpc_array_append_value(a, d);
            xpc_release(d);
        }
        xpc_dictionary_set_value(reply, "drives", a);
        xpc_release(a);
    } else if (what && !strcmp(what, "open") && bsd) take(bsd, reply);
    else if (what && !strcmp(what, "flush")) xpc_dictionary_set_bool(reply, "ok", s_fd >= 0 && !ioctl(s_fd, DKIOCSYNCHRONIZECACHE));
    else if (what && !strcmp(what, "close")) let_go();
    xpc_connection_send_message(peer, reply);
    xpc_release(reply);
}

static bool held(DADiskRef d)
{
    const char *b = DADiskGetBSDName(d);
    pthread_mutex_lock(&s_lock);
    const size_t l = strlen(s_held);
    const bool y = l && b && !strncmp(b, s_held, l) && (!b[l] || b[l] == 's');
    pthread_mutex_unlock(&s_lock);
    return y;
}
static DADissenterRef may_mount(DADiskRef d, void *ctx) { (void)ctx; return held(d) ? DADissenterCreate(NULL, kDAReturnExclusiveAccess, CFSTR("Tape Deck Sim is using it")) : NULL; }
static void went(DADiskRef d, void *ctx)
{
    (void)ctx;
    const char *b = DADiskGetBSDName(d);
    if (!held(d) || !b || strchr(b + 4, 's')) return;                         /* a part of it: "disk4s1" */
    xpc_object_t m = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_bool(m, "gone", true);
    dispatch_async(s_work, ^{ if (s_peer) xpc_connection_send_message(s_peer, m); xpc_release(m); });
}

static void comes(xpc_connection_t peer)
{
    xpc_retain(peer);
    xpc_connection_set_target_queue(peer, s_work);
    xpc_connection_set_event_handler(peer, ^(xpc_object_t q) {
        if (xpc_get_type(q) == XPC_TYPE_DICTIONARY) asked(peer, q);
        else if (q == XPC_ERROR_CONNECTION_INVALID) { if (s_peer == peer) { s_peer = NULL; let_go(); } xpc_release(peer); }      /* the app has quit */
    });
    dispatch_sync(s_work, ^{ s_peer = peer; });
    xpc_connection_resume(peer);
}
int main(void)
{
    s_work = dispatch_queue_create("drives", NULL);
    s_da = DASessionCreate(NULL);
    DASessionSetDispatchQueue(s_da, dispatch_queue_create("disks", NULL));
    DARegisterDiskMountApprovalCallback(s_da, NULL, may_mount, NULL);
    DARegisterDiskDisappearedCallback(s_da, NULL, went, NULL);
    xpc_main(comes);
}
