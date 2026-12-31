/* See put_path.h */
#include "server/put_path.h"
#include "audiofiles/media_read.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

static bool kept(const char *name)
{
    static const char *const beside[] = { ".jpg", ".jpeg", ".png", ".lrc" };
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) return false;
    if (media_fmt_from_path(name) != MF_UNKNOWN) return true;
    for (size_t i = 0; i < sizeof beside / sizeof *beside; i++) if (!strcasecmp(dot, beside[i])) return true;
    return false;
}
bool put_path(const char *root, const char *asked, char *out, size_t cap)
{
    size_t n = strlen(root), last = 0;
    if (n >= cap) return false;
    memcpy(out, root, n + 1);
    for (const char *p = asked; *p; ) {
        size_t len = strcspn(p, "/");
        const char *next = p + len + (p[len] == '/');
        const bool folder = p[len] == '/';
        while (len && (*p == ' ')) { p++; len--; }
        if (len && *p == '.') return false;                 /* hidden, or the way up */
        while (len && (p[len - 1] == ' ' || p[len - 1] == '.')) len--;       /* FAT drops these: the name would be another one */
        if (!len && !folder) return false;
        if (len) {
            if (n + 1 + len >= cap) return false;
            out[n++] = '/';
            last = n;
            for (size_t i = 0; i < len; i++) {
                const unsigned char c = (unsigned char)p[i];
                out[n++] = c < 32 || c == 127 || strchr("\\:*?\"<>|", c) ? '_' : (char)c;
            }
            out[n] = 0;
        }
        p = next;
        if (folder && !*p) return false;                    /* a folder alone */
    }
    return last && kept(out + last);
}
bool put_path_other(const char *path, int k, char *out, size_t cap)
{
    const char *dot = strrchr(path, '.');
    const int n = k < 2 || !dot ? snprintf(out, cap, "%s", path) : snprintf(out, cap, "%.*s (%d)%s", (int)(dot - path), path, k, dot);
    return n >= 0 && (size_t)n < cap;
}
