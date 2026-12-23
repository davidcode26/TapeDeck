/* Xcode links an app only if it compiles something itself. All the rest is in libdeck.a, which lib.sh makes. */
extern int ios_links_the_library;
int ios_links_the_library = 1;
