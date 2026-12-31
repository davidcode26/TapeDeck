#include "lib/device.h"
#include "songid/song_id.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined TD_APP && defined __ANDROID__
#define KIND "android"
#elif defined TD_APP
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#define KIND "iphone"
#else
#define KIND "mac"
#endif
#else
#define KIND "deck"
#endif

const char *device_name(const char *dir) { const char *s = strrchr(dir, '/'); return s ? s + 1 : dir; }

bool device_dir(const char *root, char *out, size_t cap)
{
    char p[260], tmp[270], name[40] = "";
    snprintf(p, sizeof p, "%s/device.txt", root);
    FILE *f = fopen(p, "rb");
    if (f) {
        if (!fgets(name, sizeof name, f)) name[0] = 0;
        fclose(f);
        name[strcspn(name, "\r\n")] = 0;
    }
    if (!name[0] || name[0] == '.' || strpbrk(name, "/\\:*?\"<>|")) {         /* new, or damaged */
        snprintf(name, sizeof name, KIND "-%04x", (unsigned)(file_id_random() & 0xFFFF));
        snprintf(tmp, sizeof tmp, "%s.tmp", p);
        if (!(f = fopen(tmp, "wb"))) return false;
        bool ok = fprintf(f, "%s\n", name) > 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
        ok = fclose(f) == 0 && ok;
        remove(p);
        if (!ok || rename(tmp, p)) return false;
    }
    if ((size_t)snprintf(out, cap, "%s/Sync", root) >= cap) return false;
    mkdir(out, 0775);
    if ((size_t)snprintf(out, cap, "%s/Sync/%s", root, name) >= cap) return false;
    mkdir(out, 0775);
    struct stat st;
    return stat(out, &st) == 0;
}
