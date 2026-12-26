/* What plays, for the Control Center and the lock screen, and their buttons, the keyboard's and those of headphones: to the deck they are a
 * speaker's. In the iPhone app, too. */
#import <MediaPlayer/MediaPlayer.h>
#import <QuartzCore/QuartzCore.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
typedef UIImage picture_t;
void ios_play_soon(void);                                /* ios/voice.m */
void ios_tape(NSMutableDictionary *info, NSString *key, UIImage *cover, NSString *title, NSString *artist, bool radio, bool turns);      /* ios/tape.m */
UIImage *ios_tape_art(NSString *title, NSString *artist, bool radio);
#else
#import <Cocoa/Cocoa.h>
typedef NSImage picture_t;
#endif
#include "chip.h"
#include "mac.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "bt/bt_avrc_play.h"
#include "play/player.h"

/* all on the main queue */
static NSMutableDictionary *s_info;
static uint32_t s_art_id = 0xFFFFFFFFu, s_id = 0xFFFFFFFFu;
static MPMediaItemArtwork *s_art;
static picture_t *s_cover;
static bool s_plays;
static double s_pos;                                    /* seconds, at s_at */
static CFTimeInterval s_at;

static void show(void)
{
    MPNowPlayingInfoCenter *c = MPNowPlayingInfoCenter.defaultCenter;
#if !TARGET_OS_IPHONE                                    /* iOS sees it by the sound */
    c.playbackState = !s_info ? MPNowPlayingPlaybackStateStopped : s_plays ? MPNowPlayingPlaybackStatePlaying : MPNowPlayingPlaybackStatePaused;
#endif
    if (!s_info) { c.nowPlayingInfo = nil; return; }
    s_info[MPMediaItemPropertyArtwork] = s_art_id == s_id ? s_art : nil;
#if TARGET_OS_IPHONE
    if (s_art_id == s_id) {
        NSString *t = s_info[MPMediaItemPropertyTitle], *a = s_info[MPMediaItemPropertyArtist];
        const bool radio = [s_info[MPNowPlayingInfoPropertyIsLiveStream] boolValue];
        if (!s_art) {                                   /* no cover: the cassette, drawn once for a song */
            static MPMediaItemArtwork *plain;
            static NSString *its;
            NSString *key = [NSString stringWithFormat:@"%u %d %@ %@", s_id, radio, t, a];
            if (![its isEqualToString:key]) {
                UIImage *i = ios_tape_art(t, a, radio);
                plain = [[MPMediaItemArtwork alloc] initWithBoundsSize:i.size requestHandler:^(CGSize s) { return i; }];
                its = key;
            }
            s_info[MPMediaItemPropertyArtwork] = plain;
        }
        ios_tape(s_info, [NSString stringWithFormat:@"%u %d %p %@ %@", s_id, radio, s_cover, t, a], s_cover, t, a, radio, s_plays);
    }
#endif
    s_info[MPNowPlayingInfoPropertyElapsedPlaybackTime] = @(s_pos);
    s_info[MPNowPlayingInfoPropertyPlaybackRate] = @(s_plays ? 1.0 : 0.0);
    c.nowPlayingInfo = s_info;
}
static void at(uint32_t ms) { s_pos = ms / 1000.0; s_at = CACurrentMediaTime(); }

static void heard(void *arg, esp_event_base_t b, int32_t id, void *data)
{
    (void)arg; (void)b;
    if (id == TD_EVT_PLAYBACK_TRACK) {
        const td_now_playing_t *n = data;
        const uint32_t song = n->id;
        const bool radio = n->radio;
        NSMutableDictionary *d = [NSMutableDictionary dictionary];
        d[MPMediaItemPropertyTitle] = @(n->title[0] ? n->title : n->album) ?: @"";
        d[MPMediaItemPropertyArtist] = @(n->artist) ?: @"";
        d[MPMediaItemPropertyAlbumTitle] = @(n->album) ?: @"";
        if (radio) d[MPNowPlayingInfoPropertyIsLiveStream] = @YES;
        else d[MPMediaItemPropertyPlaybackDuration] = @(n->duration_ms / 1000.0);
        dispatch_async(dispatch_get_main_queue(), ^{ s_info = d; s_id = song; at(0); show(); });
    } else if (id == TD_EVT_PLAYBACK_STATE) {
        const td_play_state_t st = *(const td_play_state_t *)data;
        const uint32_t ms = player_position_ms();
        dispatch_async(dispatch_get_main_queue(), ^{
            s_plays = st == TD_PLAY_PLAYING;
            if (st == TD_PLAY_STOPPED) s_info = nil; else at(ms);
            show();
        });
    } else if (id == TD_EVT_PLAYBACK_POS) {
        const uint32_t ms = *(const uint32_t *)data;
        dispatch_async(dispatch_get_main_queue(), ^{    /* iOS counts by itself: only when it was wound */
            const double now = s_pos + (s_plays ? CACurrentMediaTime() - s_at : 0);
            if (s_info && fabs(ms / 1000.0 - now) > 2) { at(ms); show(); }
        });
    }
}

void bt_avrc_play_set_art(const uint8_t *img, size_t len, uint32_t id)       /* the player has found the cover */
{
    NSData *d = img ? [NSData dataWithBytes:img length:len] : nil;
    dispatch_async(dispatch_get_main_queue(), ^{
        picture_t *i = d ? [[picture_t alloc] initWithData:d] : nil;
        s_cover = i;
        s_art = i ? [[MPMediaItemArtwork alloc] initWithBoundsSize:i.size requestHandler:^(CGSize s) { return i; }] : nil;
        s_art_id = id;
        if (s_info) show();
    });
}

static MPRemoteCommandHandlerStatus press(td_key_t k)
{
#if TARGET_OS_IPHONE                                     /* iOS may start the app just for this: a car that goes on with the last music */
    if (!mac_ready) { if (k != TD_KEY_PLAY) return MPRemoteCommandHandlerStatusCommandFailed; ios_play_soon(); return MPRemoteCommandHandlerStatusSuccess; }
#endif
    const deck_state_t st = app_state_get();
    if (k == TD_KEY_PLAY && st == DECK_STOPPED) { td_key(k, false); return MPRemoteCommandHandlerStatusSuccess; }
    const td_key_event_t e = { .key = k };
    return td_post(TD_EVT_SPEAKER_REMOTE, &e, sizeof e) == ESP_OK ? MPRemoteCommandHandlerStatusSuccess : MPRemoteCommandHandlerStatusCommandFailed;
}
void mac_remote_press(int key) { press((td_key_t)key); }
void mac_remote_start(void)
{
    MPRemoteCommandCenter *c = MPRemoteCommandCenter.sharedCommandCenter;
    [c.playCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { return press(TD_KEY_PLAY); }];
    [c.pauseCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { return press(TD_KEY_PAUSE); }];
    [c.togglePlayPauseCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { return press(s_plays ? TD_KEY_PAUSE : TD_KEY_PLAY); }];
    [c.nextTrackCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { return press(TD_KEY_FF); }];
    [c.previousTrackCommand addTargetWithHandler:^(MPRemoteCommandEvent *e) { return press(TD_KEY_REW); }];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        while (!mac_ready) usleep(50000);
        td_subscribe(ESP_EVENT_ANY_ID, heard, NULL);
    });
}
