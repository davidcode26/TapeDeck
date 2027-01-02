#include "lib/device.h"
#include "songid/song_id.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined TD_APP && defined __ANDROID__
#define KIND "android"
#elif defined TD_APP
#ifdef __APPLE__                            /* the tests run on Linux, too */
#include <TargetConditionals.h>
#endif
#if defined TARGET_OS_IPHONE && TARGET_OS_IPHONE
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

bool device_next_edition(const char *dir)
{
    char p[260], tmp[270], b[16] = "";
    snprintf(p, sizeof p, "%s/edition.txt", dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    FILE *f = fopen(p, "rb");
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    if (!(f = fopen(tmp, "wb"))) return false;
    bool ok = fprintf(f, "%u\n", (unsigned)strtoul(b, NULL, 10) + 1) > 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = fclose(f) == 0 && ok;
    if (ok && rename(tmp, p) == 0) return true;
    if (ok) remove(p);                          /* FAT doesn't replace a file */
    return ok && rename(tmp, p) == 0;
}
