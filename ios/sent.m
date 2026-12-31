/* Links that Tape Deck's entry in other apps' Share lists has left in the keychain (send/send.m): the songs they lead to are fetched, if that needs
 * no sign-in. */
#define CARD_C                                          /* fopen and the others are iOS's here */
#import <UIKit/UIKit.h>
#import <Security/Security.h>
#include "ios.h"
#include "chip.h"
#include "mac.h"
#include "audiofiles/media_read.h"
#include "ui/ui.h"

static const char *TAG = "sent";

/* A page instead of a file: many cloud drives show one, and give the file itself if they are asked so */
static NSURL *itself(NSURL *u)
{
    NSURLComponents *c = [NSURLComponents componentsWithURL:u resolvingAgainstBaseURL:YES];
    NSMutableArray *q = [NSMutableArray new];
    for (NSURLQueryItem *i in c.queryItems) if (![@[ @"dl", @"download" ] containsObject:i.name]) [q addObject:i];
    [q addObject:[NSURLQueryItem queryItemWithName:@"dl" value:@"1"]];
    [q addObject:[NSURLQueryItem queryItemWithName:@"download" value:@"1"]];
    c.queryItems = q;
    return c.URL;
}
/* what the server calls it, if that is a song's name; else a name by what it says it is. nil: no song */
static NSString *name_of(NSURLResponse *r)
{
    static NSDictionary *is;
    if (!is) is = @{ @"audio/mpeg": @"mp3", @"audio/mp3": @"mp3", @"audio/mp4": @"m4a", @"audio/x-m4a": @"m4a", @"audio/m4a": @"m4a", @"audio/flac": @"flac", @"audio/x-flac": @"flac", @"audio/wav": @"wav",
                     @"audio/x-wav": @"wav", @"audio/wave": @"wav", @"audio/vnd.wave": @"wav", @"audio/ogg": @"ogg", @"audio/opus": @"opus", @"audio/aiff": @"aiff", @"audio/x-aiff": @"aiff", @"audio/x-ms-wma": @"wma" };
    NSString *n = [r.suggestedFilename.lastPathComponent stringByReplacingOccurrencesOfString:@":" withString:@"-"], *type = r.MIMEType.lowercaseString;
    if ([type isEqualToString:@"text/html"]) return nil;
    if (n.length && media_fmt_from_path(n.fileSystemRepresentation) != MF_UNKNOWN) return n;
    return is[type] ? [n.length ? n.stringByDeletingPathExtension : @"Song" stringByAppendingPathExtension:is[type]] : nil;
}
static void fetch(NSURL *u, bool again)
{
    NSURLSessionDownloadTask *t = [NSURLSession.sharedSession downloadTaskWithURL:u completionHandler:^(NSURL *file, NSURLResponse *r, NSError *e) {
        const long code = [r isKindOfClass:NSHTTPURLResponse.class] ? (long)((NSHTTPURLResponse *)r).statusCode : 0;
        ESP_LOGI(TAG, "%s: %ld, %s%s%s", u.host.UTF8String, code, (r.MIMEType ?: @"nothing").UTF8String, e ? ", " : "", e ? e.localizedDescription.UTF8String : "");      /* never the address: whoever has it has the song */
        if (e || !file) { ui_flash("The link can't be reached"); return; }
        NSString *name = code == 200 ? name_of(r) : nil;
        if (!name) {
            if (code == 200 && !again && [r.MIMEType.lowercaseString isEqualToString:@"text/html"]) fetch(itself(u), true);
            else ui_flash(code == 401 || code == 403 ? "That link needs a sign-in" : code == 200 ? "That link leads to a page, not to a song" : "There is nothing at that link");
            return;
        }
        NSFileManager *m = NSFileManager.defaultManager;       /* the file is gone when this returns */
        NSString *to = [[@(ios_docs) stringByAppendingPathComponent:@"Inbox"] stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        [m createDirectoryAtPath:to withIntermediateDirectories:YES attributes:nil error:nil];
        to = [to stringByAppendingPathComponent:name];
        if ([m moveItemAtPath:file.path toPath:to error:nil]) ios_open(@[ [NSURL fileURLWithPath:to] ]); else ui_flash("There is no room for that song");
    }];
    [t resume];
}
void ios_sent_look(void)
{
    NSDictionary *which = @{ (id)kSecClass: (id)kSecClassGenericPassword, (id)kSecAttrService: @"sent" };
    NSMutableDictionary *ask = [which mutableCopy];
    ask[(id)kSecMatchLimit] = (id)kSecMatchLimitAll;
    ask[(id)kSecReturnData] = @YES;
    ask[(id)kSecReturnAttributes] = @YES;
    CFTypeRef got = NULL;
    if (SecItemCopyMatching((CFDictionaryRef)ask, &got) != errSecSuccess) return;
    NSMutableArray<NSURL *> *links = [NSMutableArray new];
    for (NSDictionary *one in (__bridge_transfer NSArray *)got) {
        NSMutableDictionary *it = [which mutableCopy];
        it[(id)kSecAttrAccount] = one[(id)kSecAttrAccount];
        SecItemDelete((CFDictionaryRef)it);
        NSArray<NSString *> *part = [[[NSString alloc] initWithData:one[(id)kSecValueData] encoding:NSUTF8StringEncoding] componentsSeparatedByString:@"\f"];
        for (NSString *l in [part.firstObject componentsSeparatedByString:@"\n"]) if (l.length) ESP_LOGI(TAG, "%s", l.UTF8String);
        for (NSString *l in part.count > 1 ? [part[1] componentsSeparatedByString:@"\n"] : @[]) { NSURL *u = l.length ? [NSURL URLWithString:l] : nil; if (u) [links addObject:u]; }
    }
    if (!links.count) return;
    for (int i = 0; !mac_ready && i < 200; i++) usleep(100000);
    ui_flash("Fetching what the link leads to");
    NSString *inbox = [@(ios_docs) stringByAppendingPathComponent:@"Inbox"];
    for (NSString *d in [NSFileManager.defaultManager contentsOfDirectoryAtPath:inbox error:nil]) rmdir([inbox stringByAppendingPathComponent:d].fileSystemRepresentation);       /* those of last time, if they are empty */
    for (NSURL *u in links) fetch(u, false);
}
