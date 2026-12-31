#pragma once
/* Where a file goes that a browser sends: its folders are kept, under the folder of the songs */
#include <stdbool.h>
#include <stddef.h>

/* asked: "Folder/Sub/01 Song.mp3", as the browser has it. root: what comes before it, without a / at its end. false: it isn't kept: no
 * song, cover or lyrics, a hidden file, a way out of the folder, or too long */
bool put_path(const char *root, const char *asked, char *out, size_t cap);
/* The k-th name for it if there is another one of that name: k 1 is the path itself, 2 "01 Song (2).mp3" */
bool put_path_other(const char *path, int k, char *out, size_t cap);
