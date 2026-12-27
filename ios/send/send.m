/* Tape Deck in the list that Share opens in other apps, for what isn't a file: files as such go to share.m, and folders to import.m, which fetches them
 * bit by bit. Of a link the address is left in the keychain, where the app finds it (sent.m) and fetches the song: a folder in common would have to be
 * registered with Apple by hand. What else there was is noted by its kind, for the app's log. The App Store wants NSExtensionActivationRule to name what
 * is taken: to be done once it is known what the cloud drives send. */
#import <UIKit/UIKit.h>
#import <Security/Security.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

@interface Send : UIViewController
@end
@implementation Send {
    NSMutableString *_kinds, *_addresses;
    int _links, _left;
    bool _begun;
}
static NSString *kind_of(NSItemProvider *p, bool *file)
{
    NSString *link = nil, *any = nil, *is = nil;
    for (NSString *k in p.registeredTypeIdentifiers) {
        UTType *t = [UTType typeWithIdentifier:k];
        if ([t conformsToType:UTTypeURL] && ![t conformsToType:UTTypeFileURL]) link = link ?: k;
        else if ([t conformsToType:UTTypeText]) any = any ?: k;
        else if ([t conformsToType:UTTypeFolder] || [t conformsToType:UTTypeAudio] || [t conformsToType:UTTypeFileURL] || [t conformsToType:UTTypeData]) is = is ?: k;
    }
    *file = !link && is;
    return link ?: is ?: any;
}
- (void)note:(NSString *)line { @synchronized (self) { [_kinds appendFormat:@"%@\n", line]; } }
- (void)one                                               /* one more is done; after the last one it is said */
{
    dispatch_async(dispatch_get_main_queue(), ^{
        if (--self->_left > 0) return;
        NSDictionary *it = @{ (id)kSecClass: (id)kSecClassGenericPassword, (id)kSecAttrService: @"sent", (id)kSecAttrAccount: NSUUID.UUID.UUIDString,
                              (id)kSecAttrAccessGroup: [NSBundle.mainBundle objectForInfoDictionaryKey:@"TDGroup"], (id)kSecAttrAccessible: (id)kSecAttrAccessibleAfterFirstUnlock,
                              (id)kSecValueData: [[self->_kinds stringByAppendingFormat:@"\f%@", self->_addresses] dataUsingEncoding:NSUTF8StringEncoding] };
        const OSStatus no = SecItemAdd((CFDictionaryRef)it, NULL);
        NSString *say = no ? [NSString stringWithFormat:@"It couldn't be passed on to Tape Deck (%d).", (int)no]
                      : self->_links ? @"That is a link. Open Tape Deck: it tries to fetch the song from there." : @"There was no link to a song in what that app sent.";
        UIAlertController *a = [UIAlertController alertControllerWithTitle:@"Tape Deck" message:say preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) { [self.extensionContext completeRequestReturningItems:@[] completionHandler:nil]; }]];
        [self presentViewController:a animated:YES completion:nil];
    });
}
- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    if (_begun) return;
    _begun = true;
    _kinds = [NSMutableString new];
    _addresses = [NSMutableString new];
    UIActivityIndicatorView *w = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleLarge];
    w.center = CGPointMake(CGRectGetMidX(self.view.bounds), CGRectGetMidY(self.view.bounds));
    [self.view addSubview:w];
    [w startAnimating];
    NSMutableArray<NSItemProvider *> *all = [NSMutableArray new];
    for (NSExtensionItem *i in self.extensionContext.inputItems) [all addObjectsFromArray:i.attachments ?: @[]];
    _left = 1;
    for (NSItemProvider *p in all) {
        bool file;
        NSString *k = kind_of(p, &file);
        [self note:[NSString stringWithFormat:@"%@: %@", k ?: @"nothing known", [p.registeredTypeIdentifiers componentsJoinedByString:@", "]]];
        if (!k || file) continue;
        _left++;
        /* whoever has the link has the folder: only where it leads is noted */
        [p loadItemForTypeIdentifier:k options:nil completionHandler:^(id<NSSecureCoding> x, NSError *e) {
            NSURL *u = [(id)x isKindOfClass:NSURL.class] ? (NSURL *)x : [(id)x isKindOfClass:NSString.class] ? [NSURL URLWithString:(NSString *)x] : nil;
            [self note:[NSString stringWithFormat:@"  a %@, to %@", NSStringFromClass([(id)x class]) ?: @"nothing", u.host ?: @"nowhere"]];
            if (u.host && [u.scheme.lowercaseString hasPrefix:@"http"]) @synchronized (self) { self->_links++; [self->_addresses appendFormat:@"%@\n", u.absoluteString]; }
            [self one];
        }];
    }
    [self one];
}
@end
