package tapedeck;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ServiceInfo;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.Icon;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.MediaMetadata;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.util.Log;
import java.nio.charset.StandardCharsets;

/**
 * While something plays: the notification with its buttons, also on the lock screen, which keeps Android from stopping the app out of sight;
 * the phone kept awake; and making way for calls and other apps. ../../remote.c says what plays. All of it on the main thread.
 */
public final class Player extends Service {
    static native void press(int what);
    private static final int PLAY = 0, PAUSE = 1, NEXT = 2, BACK = 3;                    // remote.c
    private static final int STOPPED = 0, PLAYING = 1, PAUSED = 2, WAITING = 3;          // td_play_state_t
    private static final int NOTE = 1;
    private static final long REST = 10 * 60_000;                                       // paused for so long: Android may stop the app when it needs the memory

    private static final Handler main = new Handler(Looper.getMainLooper());
    private static Context app;
    private static AudioManager sound;
    private static MediaSession session;
    private static PowerManager.WakeLock awake;
    private static AudioFocusRequest wish;
    private static Player on;                                                           // the service, while there is one
    private static boolean asked;                                                       // it was, and isn't there yet
    private static int st = STOPPED, id = -1, artId = -2, ms = -1, pos;
    private static long posAt;
    private static String title = "", artist = "", album = "";
    private static Bitmap cover, plain;
    private static boolean has, resume;                                                 // the sound is ours; it was taken for a while and goes on then

    static void begin(Context c) {
        app = c;
        sound = c.getSystemService(AudioManager.class);
        awake = c.getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "TapeDeck:plays");
        awake.setReferenceCounted(false);
        c.getSystemService(NotificationManager.class).createNotificationChannel(channel());
        wish = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
            .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
            .setOnAudioFocusChangeListener(Player::focus, main).build();
        c.registerReceiver(new BroadcastReceiver() {                                    // headphones pulled out: not on to the loudspeaker
            @Override public void onReceive(Context x, Intent i) { if (st == PLAYING || st == WAITING) press(PAUSE); }
        }, new IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY));
        session = new MediaSession(c, "Tape Deck");
        session.setSessionActivity(open());
        session.setCallback(new MediaSession.Callback() {
            @Override public void onPlay() { press(PLAY); }
            @Override public void onPause() { resume = false; press(PAUSE); }
            @Override public void onStop() { resume = false; press(PAUSE); }
            @Override public void onSkipToNext() { press(NEXT); }
            @Override public void onSkipToPrevious() { press(BACK); }
            @Override public void onPlayFromMediaId(String id, android.os.Bundle x) { Car.tapped(id); }
            @Override public void onPlayFromSearch(String words, android.os.Bundle x) { Car.heard(words, x); }
        }, main);
        final android.os.Bundle room = new android.os.Bundle();                         // the car leaves the two their places
        room.putBoolean("android.media.playback.ALWAYS_RESERVE_SPACE_FOR.ACTION_SKIP_TO_NEXT", true);
        room.putBoolean("android.media.playback.ALWAYS_RESERVE_SPACE_FOR.ACTION_SKIP_TO_PREVIOUS", true);
        session.setExtras(room);
        say(PlaybackState.STATE_STOPPED, null);
    }
    /* ---- for the car (Car.java) ---- */
    static MediaSession.Token token() { return session.getSessionToken(); }
    private static final Runnable late = () -> cant("Tape Deck has nothing to play right now.");
    static void waits() { main.post(() -> { say(PlaybackState.STATE_BUFFERING, null); main.removeCallbacks(late); main.postDelayed(late, 20_000); }); }
    static void will() { main.postDelayed(() -> { if (st == PLAYING) { main.removeCallbacks(late); tell(); } }, 1000); }      // it may have been what plays already
    static void cant(String why) {
        main.post(() -> {
            main.removeCallbacks(late);
            say(st == PLAYING ? PlaybackState.STATE_PLAYING : st == WAITING ? PlaybackState.STATE_BUFFERING : PlaybackState.STATE_ERROR, why);      // what plays goes on
        });
    }
    private static void say(int state, String why) {
        final PlaybackState.Builder b = new PlaybackState.Builder()
            .setActions(PlaybackState.ACTION_PLAY | PlaybackState.ACTION_PAUSE | PlaybackState.ACTION_PLAY_PAUSE | PlaybackState.ACTION_STOP | PlaybackState.ACTION_SKIP_TO_NEXT
                | PlaybackState.ACTION_SKIP_TO_PREVIOUS | PlaybackState.ACTION_PLAY_FROM_MEDIA_ID | PlaybackState.ACTION_PLAY_FROM_SEARCH)
            .setState(state, pos, st == PLAYING ? 1 : 0, posAt);
        if (why != null) b.setErrorMessage(why);
        session.setPlaybackState(b.build());
    }
    private static NotificationChannel channel() {
        final NotificationChannel n = new NotificationChannel("plays", "What plays", NotificationManager.IMPORTANCE_LOW);
        n.setShowBadge(false);
        return n;
    }
    private static PendingIntent open() { return PendingIntent.getActivity(app, 0, new Intent(app, Deck.class), PendingIntent.FLAG_IMMUTABLE); }

    /* ---- called by remote.c, on any thread ---- */
    static void track(int song, byte[] t, byte[] a, byte[] l, int long_) {
        final String tt = text(t), aa = text(a), ll = text(l);
        main.post(() -> { id = song; title = tt; artist = aa; album = ll; ms = long_; pos = 0; posAt = now(); tell(); });
    }
    static void state(int s, int at) {
        main.post(() -> {
            final int was = st;
            st = s;
            pos = at;
            posAt = now();
            final boolean plays = s == PLAYING || s == WAITING;
            if (s == PLAYING) main.removeCallbacks(late);
            if (plays) {
                resume = false;
                awake.acquire();
                if (!has) {
                    has = sound.requestAudioFocus(wish) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
                    if (!has) press(PAUSE);                                             // during a call
                }
            } else {
                awake.release();
                if (!resume) leave();
            }
            if (s != was || !plays) main.removeCallbacks(rest);
            if (s == PAUSED) main.postDelayed(rest, REST);
            tell();
        });
    }
    static void at(int p) {                                                             // Android counts by itself: only when it was wound
        main.post(() -> {
            final long guess = pos + (st == PLAYING ? now() - posAt : 0);
            if (st == STOPPED || Math.abs(p - guess) <= 2000) return;
            pos = p;
            posAt = now();
            tell();
        });
    }
    static void art(int song, byte[] img) {
        final Bitmap b = img != null ? small(img, 1000) : null;
        main.post(() -> { cover = b; artId = song; if (st != STOPPED) tell(); });
    }
    static int loud() { final int most = sound.getStreamMaxVolume(AudioManager.STREAM_MUSIC); return Math.round(127f * sound.getStreamVolume(AudioManager.STREAM_MUSIC) / most); }
    static void louder(int v) {
        if (loud() == v) return;
        try { sound.setStreamVolume(AudioManager.STREAM_MUSIC, Math.round(v * sound.getStreamMaxVolume(AudioManager.STREAM_MUSIC) / 127f), 0); }
        catch (SecurityException e) { Log.w("TapeDeck", "the volume can't be set now", e); }      // do not disturb
    }

    private static String text(byte[] b) { return new String(b, StandardCharsets.UTF_8); }
    private static long now() { return android.os.SystemClock.elapsedRealtime(); }
    static Bitmap small(byte[] img, int most) {
        final BitmapFactory.Options o = new BitmapFactory.Options();
        o.inJustDecodeBounds = true;
        BitmapFactory.decodeByteArray(img, 0, img.length, o);
        o.inJustDecodeBounds = false;
        for (o.inSampleSize = 1; Math.max(o.outWidth, o.outHeight) / o.inSampleSize > most; ) o.inSampleSize *= 2;
        return BitmapFactory.decodeByteArray(img, 0, img.length, o);
    }
    private static Bitmap picture() {                                                   // no cover: the app's icon
        return artId == id && cover != null ? cover : cassette();
    }
    static synchronized Bitmap cassette() {
        if (plain == null) {
            final Drawable d = app.getApplicationInfo().loadIcon(app.getPackageManager());
            plain = Bitmap.createBitmap(512, 512, Bitmap.Config.ARGB_8888);
            d.setBounds(0, 0, 512, 512);
            d.draw(new Canvas(plain));
        }
        return plain;
    }

    /* ---- other apps' sound ---- */
    private static void leave() { if (has) { has = false; sound.abandonAudioFocusRequest(wish); } }
    private static void focus(int change) {
        Log.i("TapeDeck", "Android's sound: " + change);
        final boolean plays = st == PLAYING || st == WAITING;
        if (change == AudioManager.AUDIOFOCUS_GAIN) { if (resume) { resume = false; press(PLAY); } }
        else if (change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT) { if (plays) { resume = true; press(PAUSE); } }      // a call
        else if (change == AudioManager.AUDIOFOCUS_LOSS) { has = resume = false; if (plays) press(PAUSE); }             // another player
    }                                                                                   // only softer for a moment: Android does it

    /* ---- the notification ---- */
    private static void tell() {
        if (st == STOPPED) {
            session.setActive(false);
            say(PlaybackState.STATE_STOPPED, null);
            if (on != null) on.end();
            return;
        }
        final MediaMetadata.Builder m = new MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_TITLE, title).putString(MediaMetadata.METADATA_KEY_ARTIST, artist)
            .putString(MediaMetadata.METADATA_KEY_ALBUM, album).putLong(MediaMetadata.METADATA_KEY_DURATION, ms);
        if (artId == id || cover == null) m.putBitmap(MediaMetadata.METADATA_KEY_ALBUM_ART, picture());
        session.setMetadata(m.build());
        say(st == PLAYING ? PlaybackState.STATE_PLAYING : st == WAITING ? PlaybackState.STATE_BUFFERING : PlaybackState.STATE_PAUSED, null);
        session.setActive(true);
        if (on != null && on.front) app.getSystemService(NotificationManager.class).notify(NOTE, note());
        else if (st != PAUSED && !asked) {
            try { app.startForegroundService(new Intent(app, Player.class)); asked = true; }
            catch (RuntimeException e) { Log.w("TapeDeck", "Android doesn't let it play on out of sight", e); }
        } else if (on != null) app.getSystemService(NotificationManager.class).notify(NOTE, note());
    }
    private static Notification.Action button(int icon, String name, int what) {
        return new Notification.Action.Builder(Icon.createWithResource(app, icon), name,
            PendingIntent.getService(app, 1 + what, new Intent(app, Player.class).putExtra("press", what), PendingIntent.FLAG_IMMUTABLE)).build();
    }
    private static Notification note() {
        final boolean plays = st != PAUSED;
        return new Notification.Builder(app, "plays").setSmallIcon(app.getResources().getIdentifier("tape", "drawable", "local.tapedeck.android"))
            .setContentTitle(title).setContentText(artist).setLargeIcon(picture()).setContentIntent(open()).setOngoing(plays).setShowWhen(false)
            .setVisibility(Notification.VISIBILITY_PUBLIC).setCategory(Notification.CATEGORY_TRANSPORT)
            .addAction(button(android.R.drawable.ic_media_previous, "Back", BACK))
            .addAction(plays ? button(android.R.drawable.ic_media_pause, "Pause", PAUSE) : button(android.R.drawable.ic_media_play, "Play", PLAY))
            .addAction(button(android.R.drawable.ic_media_next, "Next", NEXT))
            .setStyle(new Notification.MediaStyle().setMediaSession(session.getSessionToken()).setShowActionsInCompactView(0, 1, 2)).build();
    }

    /* ---- the service ---- */
    private boolean front;
    private static final Runnable rest = () -> { if (on != null && st == PAUSED) { on.front = false; on.stopForeground(STOP_FOREGROUND_DETACH); } };
    @Override public IBinder onBind(Intent i) { return null; }
    @Override public void onCreate() { on = this; }
    @Override public int onStartCommand(Intent i, int flags, int start) {
        asked = false;
        final int what = i != null ? i.getIntExtra("press", -1) : -1;
        if (what >= 0) { if (what == PAUSE) resume = false; press(what); return START_NOT_STICKY; }
        startForeground(NOTE, note(), ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
        front = true;
        if (st == STOPPED) end();                                                       // it was over before Android had started this
        return START_NOT_STICKY;
    }
    private void end() { front = false; stopForeground(STOP_FOREGROUND_REMOVE); stopSelf(); }
    @Override public void onTaskRemoved(Intent i) { if (st != PLAYING && st != WAITING) end(); }     // wiped away
    @Override public void onDestroy() { if (on == this) on = null; }
}
