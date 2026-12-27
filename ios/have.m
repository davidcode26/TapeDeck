#define CARD_C                                          /* fopen and the others are iOS's here */
#include "have.h"
#include "audiofiles/media_read.h"

bool have_wanted(NSString *name)
{
    if ([name hasPrefix:@"."]) return false;
    if (media_fmt_from_path(name.fileSystemRepresentation) != MF_UNKNOWN) return true;
    return [@[@"lrc", @"jpg", @"jpeg", @"png"] containsObject:name.pathExtension.lowercaseString];
}

void have_add(have_t *h, NSString *path, uint64_t size)
{
    NSMutableArray *a = h[@(size)];
    if (!a) h[@(size)] = a = [NSMutableArray new];
    path = path.precomposedStringWithCanonicalMapping;
    if (![a containsObject:path]) [a addObject:path];
}

have_t *have_list(NSString *root)
{
    have_t *h = [NSMutableDictionary new];
    NSDirectoryEnumerator<NSString *> *all = [NSFileManager.defaultManager enumeratorAtPath:root];
    for (;;) @autoreleasepool {
        NSString *p = all.nextObject;
        if (!p) return h;
        if ([p hasPrefix:@"Inbox/"]) { if ([p isEqualToString:@"Inbox"]) [all skipDescendants]; continue; }      /* what iOS put there for us to take in: not had yet */
        if ([p isEqualToString:@"Inbox"]) { [all skipDescendants]; continue; }
        if (!have_wanted(p.lastPathComponent)) continue;
        NSDictionary *a = all.fileAttributes;
        if ([a.fileType isEqualToString:NSFileTypeRegular] && a.fileSize) have_add(h, p, a.fileSize);
    }
}

static bool still(NSString *full, uint64_t size)       /* it may have been deleted or changed since the list was made */
{
    NSDictionary *a = [NSFileManager.defaultManager attributesOfItemAtPath:full error:nil];
    return a && a.fileSize == size;
}

static bool telling(NSString *name)                     /* a song's name that says which song it is */
{
    if (media_fmt_from_path(name.fileSystemRepresentation) == MF_UNKNOWN) return false;
    return [name.stringByDeletingPathExtension rangeOfString:@"^(\\W|\\d|_|track|titel|title|audio|piste|pista|unknown|artist|cd|disc)*$" options:NSRegularExpressionSearch | NSCaseInsensitiveSearch].location == NSNotFound;
}

NSString *have_like(have_t *h, NSString *root, NSString *path, uint64_t size)
{
    NSArray<NSString *> *want = path.precomposedStringWithCanonicalMapping.pathComponents;
    const NSUInteger n = telling(want.lastObject) ? 1 : 3;
    if (want.count < n) return nil;
    want = [want subarrayWithRange:NSMakeRange(want.count - n, n)];
    for (NSString *p in h[@(size)]) {
        NSArray *is = p.pathComponents;
        if (is.count >= n && [[is subarrayWithRange:NSMakeRange(is.count - n, n)] isEqualToArray:want] && still([root stringByAppendingPathComponent:p], size)) return p;
    }
    return nil;
}

NSString *have_same(have_t *h, NSString *root, NSString *file, uint64_t size)
{
    for (NSString *p in h[@(size)]) {
        NSString *full = [root stringByAppendingPathComponent:p];
        if (![full isEqualToString:file] && [NSFileManager.defaultManager contentsEqualAtPath:full andPath:file]) return p;
    }
    return nil;
}
