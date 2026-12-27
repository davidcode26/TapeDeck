/* Which files are here already, wherever they lie: so that a folder that comes a second time under another path doesn't bring every song
 * twice. Files can only be the same if they are equally long, and few are: so what is kept is the length of each, and the few of one
 * length are compared byte by byte. Paths are below the app's folder. One task for each list. */
#pragma once
#import <Foundation/Foundation.h>

typedef NSMutableDictionary<NSNumber *, NSMutableArray<NSString *> *> have_t;

bool      have_wanted(NSString *name);                          /* a song, a cover or lyrics, by its name */
have_t   *have_list(NSString *root);                            /* all of them below root. A second or two for a large library */
void      have_add(have_t *h, NSString *path, uint64_t size);
/* One of that length and name, in whatever folder: taken for the same without looking inside, as looking would mean to fetch it. Covers, and
 * names that many albums have ("Track 01"), must lie in a folder of the same name in one of the same name, too. nil: none */
NSString *have_like(have_t *h, NSString *root, NSString *path, uint64_t size);
NSString *have_same(have_t *h, NSString *root, NSString *file, uint64_t size);          /* one with the same bytes as this file (a full path). nil: none */
