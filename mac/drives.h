#pragma once
/* drives.m: the questions about real drives and cards */
#import <Cocoa/Cocoa.h>
#include "mac.h"
extern bool mac_scripted;                               /* questions answer themselves */
extern _Atomic int mac_answer;                          /* with this button; -1: the last one */
bool mac_next(NSString *job);                           /* what to do when the app starts next */
int  mac_ask(NSString *what, NSString *more, NSArray<NSString *> *buttons);                   /* the button's number */
/* folder.m */
void mac_pick_folder(void);
void mac_show_folder(void);
bool mac_folder_next(NSString *dir);
void mac_again(void);                                   /* main.m */
void mac_pick_drive(mac_job_t j);                       /* CARD_LIVE, OUT or IN */
void mac_format_drive(bool exfat);                      /* the one the deck is using */
