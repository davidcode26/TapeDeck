#pragma once
/* File-system helpers for the recorder. Portable (POSIX) so they are host-tested. */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RF_NAME_MAX 80   /* bytes per path component (UTF-8), keeps full paths well under FatFs' 255 */

/* FAT-safe path component: strips / \ : * ? " < > | and control chars, trims
 * leading/trailing dots and spaces, truncates on a UTF-8 boundary. Uses
 * fallback when nothing printable is left. */
void     rf_sanitize(char *dst, size_t cap, const char *src, const char *fallback);
int      rf_mkdirs(const char *dir);                      /* mkdir -p; 0 on success */
bool     rf_exists(const char *path);
/* out = "<dir>/<stem>.<ext>", or "<dir>/<stem> (N).<ext>" if taken. 0 on success. */
int      rf_unique_path(char *out, size_t cap, const char *dir, const char *stem, const char *ext);
/* The lowest number from 1 on that no file in dir begins with ("03 Title.m4a"): 1 if there is no such folder, 0 if all are taken */
unsigned rf_free_number(const char *dir);
int      rf_write_file(const char *path, const void *data, size_t len);
/* Appends an #EXTINF entry, creating the playlist with #EXTM3U if needed. */
int      rf_m3u_append(const char *playlist, const char *entry_path, uint32_t seconds,
                       const char *artist, const char *title);
/* The same for tape number `no` in dir: "Tape 07.m3u8", or whatever it has been named since ("Tape 07 Rehearsal.m3u8"). */
int      rf_tape_append(const char *dir, unsigned no, const char *entry_path, uint32_t seconds,
                        const char *artist, const char *title);
void     rf_playlists_lock(bool take);                    /* for whoever rewrites one; rf_m3u_append takes it itself */
/* A power cut while one was rewritten may have left only its new copy, complete, as "<name>.tmp": puts it in place.
 * Call before anything is added to them. Returns how many were saved. */
int      rf_playlists_repair(const char *dir);
uint64_t rf_fnv1a64(uint64_t h, const void *data, size_t len);
#define  RF_FNV64_INIT 0xcbf29ce484222325ULL

#ifdef __cplusplus
}
#endif
