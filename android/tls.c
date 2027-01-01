/* https, and the coming and going of the Wi-Fi: what only Java has (java/tapedeck/Net.java). The socket is the deck's own (../mac/net.c); Android's
 * TLS gets to see what comes and goes there, and says whether a certificate is good. What the deck asks for are ESP-IDF's functions. */
#define CHIP_NET
#include "android.h"
#include "chip.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>

struct esp_tls { int fd; bool shaking; jobject java; };
static jclass s_net;
static jmethodID s_new, s_shake, s_read, s_write, s_avail, s_watch;
enum { WANT = -2 };                                      /* Net.java's: not yet */

static bool failed(JNIEnv *e) { if (!(*e)->ExceptionCheck(e)) return false; (*e)->ExceptionDescribe(e); (*e)->ExceptionClear(e); return true; }

esp_err_t esp_crt_bundle_attach(void *conf) { (void)conf; return ESP_OK; }     /* Android's own certificates */
esp_tls_t *esp_tls_init(void) { esp_tls_t *t = calloc(1, sizeof *t); if (t) t->fd = -1; return t; }

int esp_tls_conn_new_async(const char *host, int len, int port, const esp_tls_cfg_t *c, esp_tls_t *t)
{
    JNIEnv *e = and_java();
    if (!e) return -1;
    if (t->fd < 0) {
        char name[256], num[8];
        if ((t->fd = chip_socket(AF_INET, SOCK_STREAM, 0)) < 0) return -1;     /* before the name is asked for: there may be no network */
        snprintf(name, sizeof name, "%.*s", len, host);
        snprintf(num, sizeof num, "%d", port);
        const struct addrinfo want = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };      /* the board has IPv4 only */
        struct addrinfo *a = NULL;
        if (getaddrinfo(name, num, &want, &a) || !a) return -1;
        fcntl(t->fd, F_SETFL, fcntl(t->fd, F_GETFL) | O_NONBLOCK);
        const bool ok = !connect(t->fd, a->ai_addr, a->ai_addrlen) || errno == EINPROGRESS;
        freeaddrinfo(a);
        if (!ok) return -1;
        if (c->is_plain_tcp) return 1;
        jstring n = (*e)->NewStringUTF(e, name);
        jobject j = n ? (*e)->NewObject(e, s_net, s_new, n, (jint)port, (jint)t->fd) : NULL;
        if (!failed(e) && j) t->java = (*e)->NewGlobalRef(e, j);
        if (j) (*e)->DeleteLocalRef(e, j);
        if (n) (*e)->DeleteLocalRef(e, n);
        if (!t->java) return -1;
    }
    if (!t->shaking) {
        struct pollfd p = { t->fd, POLLOUT, 0 };
        if (poll(&p, 1, c->timeout_ms) <= 0) return -1;
        int bad = 0;
        if (getsockopt(t->fd, SOL_SOCKET, SO_ERROR, &bad, &(socklen_t){ sizeof bad }) || bad) return -1;
        t->shaking = true;
    }
    const jint r = (*e)->CallIntMethod(e, t->java, s_shake);
    return failed(e) ? -1 : r;
}
static ssize_t pass(esp_tls_t *t, jmethodID how, void *p, size_t n)
{
    JNIEnv *e = and_java();
    jobject b = e ? (*e)->NewDirectByteBuffer(e, p, (jlong)n) : NULL;
    if (!b) return -1;
    const jint r = (*e)->CallIntMethod(e, t->java, how, b);
    (*e)->DeleteLocalRef(e, b);
    return failed(e) ? -1 : r == WANT ? ESP_TLS_ERR_SSL_WANT_READ : r;
}
ssize_t esp_tls_conn_write(esp_tls_t *t, const void *p, size_t n) { return t->java ? pass(t, s_write, (void *)(uintptr_t)p, n) : write(t->fd, p, n); }
ssize_t esp_tls_conn_read(esp_tls_t *t, void *p, size_t n) { return t->java ? pass(t, s_read, p, n) : read(t->fd, p, n); }
ssize_t esp_tls_get_bytes_avail(esp_tls_t *t)
{
    JNIEnv *e = t->java ? and_java() : NULL;
    if (!e) return 0;
    const jint n = (*e)->CallIntMethod(e, t->java, s_avail);
    return failed(e) ? 0 : n;
}
esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *t, int *fd) { *fd = t->fd; return ESP_OK; }
int esp_tls_conn_destroy(esp_tls_t *t)
{
    JNIEnv *e = t->java ? and_java() : NULL;
    if (e) (*e)->DeleteGlobalRef(e, t->java);
    if (t->fd >= 0) and_net_close(t->fd);
    free(t);
    return 0;
}

/* From Java: the socket. How many bytes; 0: the other side has closed it; -1: broken; WANT: not now, after as long as ms allows */
#define JAVA(ret, name) JNIEXPORT ret JNICALL Java_tapedeck_Net_##name
JAVA(jint, in)(JNIEnv *e, jclass c, jint fd, jobject b, jint at, jint n)
{
    (void)c;
    uint8_t *p = (*e)->GetDirectBufferAddress(e, b);
    for (;;) {
        const ssize_t k = read(fd, p + at, (size_t)n);
        if (k >= 0) return (jint)k;
        if (errno != EINTR) return errno == EAGAIN ? WANT : -1;
    }
}
JAVA(jint, out)(JNIEnv *e, jclass c, jint fd, jobject b, jint at, jint n, jint ms)
{
    (void)c;
    const uint8_t *p = (*e)->GetDirectBufferAddress(e, b);
    for (;;) {
        const ssize_t k = write(fd, p + at, (size_t)n);
        if (k >= 0) return (jint)k;
        if (errno == EINTR) continue;
        if (errno != EAGAIN) return -1;
        struct pollfd f = { fd, POLLOUT, 0 };
        if (ms <= 0 || poll(&f, 1, ms) <= 0) return WANT;
        ms = 0;
    }
}
JAVA(void, changed)(JNIEnv *e, jclass c, jboolean internet) { (void)e; (void)c; and_net_changed(internet); }

void and_net_watch(void)
{
    JNIEnv *e = and_java();
    if (e) { (*e)->CallStaticVoidMethod(e, s_net, s_watch); failed(e); }
}
void and_tls_load(JNIEnv *e)
{
    jclass c = (*e)->FindClass(e, "tapedeck/Net");
    s_new = (*e)->GetMethodID(e, c, "<init>", "(Ljava/lang/String;II)V");
    s_shake = (*e)->GetMethodID(e, c, "shake", "()I");
    s_read = (*e)->GetMethodID(e, c, "read", "(Ljava/nio/ByteBuffer;)I");
    s_write = (*e)->GetMethodID(e, c, "write", "(Ljava/nio/ByteBuffer;)I");
    s_avail = (*e)->GetMethodID(e, c, "avail", "()I");
    s_watch = (*e)->GetStaticMethodID(e, c, "watch", "()V");
    s_net = (*e)->NewGlobalRef(e, c);
}
