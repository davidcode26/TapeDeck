package tapedeck;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.media.MediaDescription;
import android.media.browse.MediaBrowser.MediaItem;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.provider.MediaStore;
import android.service.media.MediaBrowserService;
import android.util.Log;
import java.io.ByteArrayOutputStream;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * The library in the car: Android Auto asks this service what there is, shows it in its own way, and says what was tapped or said. So does Google's
 * assistant. It may begin with the app not running: the deck starts then, without its window. ../../car.c has the lists.
 */
public final class Car extends MediaBrowserService {
    private static native boolean there();
    private static native byte[] list(byte[] id);
    private static native byte[] play(byte[] id);
    private static native byte[] said(byte[][] what);
    private static native byte[] cover(byte[] path);
    private static native void watch();
    private static native long mark();
    private static native void with(boolean yes);                                       // screen.c: somebody is connected, so the deck doesn't rest

    private static final String ROOT = "tape deck";                                     // Android takes no empty one
    static final String COVERS = "local.tapedeck.android.covers";
    private static final String BROWSABLE = "android.media.browse.CONTENT_STYLE_BROWSABLE_HINT", PLAYABLE = "android.media.browse.CONTENT_STYLE_PLAYABLE_HINT";
    private static final String[] TABS = { "artists", "albums", "genres", "radio" };
    private static final int ROWS = 1, GRID = 2;
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static final ExecutorService one = Executors.newSingleThreadExecutor(), pictures = Executors.newSingleThreadExecutor();

    private static byte[] b(String s) { return (s == null ? "" : s).getBytes(StandardCharsets.UTF_8); }
    private static boolean started() {                                                  // not on the main thread, which starts it
        for (int i = 0; i < 300 && !there(); i++) try { Thread.sleep(50); } catch (InterruptedException e) { return false; }
        return there();
    }

    @Override public void onCreate() {
        super.onCreate();
        Deck.start(getApplicationContext());
        setSessionToken(Player.token());
        with(true);
        on = this;
        one.execute(() -> { if (!watched && started()) { watched = true; watch(); news(); } });
    }
    @Override public void onDestroy() { if (on == this) on = null; with(false); super.onDestroy(); }

    /* Songs or devices have come or gone: called by car.c, on any thread, and often several times in a row */
    private static Car on;
    private static boolean watched;                                                     // the thread's that asks
    private static long was;
    private static final Runnable look = () -> one.execute(() -> {
        final long m = mark();
        if (m == was) return;
        was = m;
        main.post(() -> { if (on != null) for (String t : TABS) on.notifyChildrenChanged(t); });
    });
    static void news() { main.removeCallbacks(look); main.postDelayed(look, 1500); }

    /* What is part of the phone, as Android Auto and the assistant are, and this app's own test. Nobody else: the library says a lot about somebody */
    private boolean may(String who, int uid) {
        if (uid == Process.myUid() || uid == Process.SYSTEM_UID) return true;
        final PackageManager p = getPackageManager();
        if (p.checkSignatures(uid, Process.myUid()) == PackageManager.SIGNATURE_MATCH) return true;
        try { return (p.getApplicationInfo(who, 0).flags & ApplicationInfo.FLAG_SYSTEM) != 0; } catch (PackageManager.NameNotFoundException e) { return false; }
    }
    @Override public BrowserRoot onGetRoot(String who, int uid, Bundle hints) {
        if (!may(who, uid)) { Log.w("TapeDeck", "not for " + who); return null; }
        if (uid != Process.myUid()) grantUriPermission(who, Uri.parse("content://" + COVERS + "/"), Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
        final Bundle b = new Bundle();
        b.putInt(BROWSABLE, ROWS);
        b.putInt(PLAYABLE, ROWS);
        return new BrowserRoot(ROOT, b);
    }
    @Override public void onLoadChildren(String id, Result<List<MediaItem>> to) {
        if (id.equals(ROOT)) { to.sendResult(tabs()); return; }
        to.detach();
        one.execute(() -> {
            final List<MediaItem> all = new ArrayList<>();
            if (started()) for (String line : new String(list(b(id)), StandardCharsets.UTF_8).split("\n")) {
                final String[] f = line.split("\t", -1);
                if (f.length == 5) all.add(item(f[0].equals("b"), f[1], f[2], f[3], f[4], null));
            }
            main.post(() -> to.sendResult(all));
        });
    }
    private static List<MediaItem> tabs() {
        final List<MediaItem> all = new ArrayList<>();
        final Bundle grid = new Bundle();
        grid.putInt(PLAYABLE, GRID);
        all.add(item(true, "artists", "Artists", "", "", null));
        all.add(item(true, "albums", "Albums", "", "", grid));
        all.add(item(true, "genres", "Genres", "", "", null));
        all.add(item(true, "radio", "Radio", "", "", null));
        return all;
    }
    private static MediaItem item(boolean opens, String id, String title, String below, String cover, Bundle how) {
        final MediaDescription.Builder d = new MediaDescription.Builder().setMediaId(id).setTitle(title).setExtras(how);
        if (!below.isEmpty()) d.setSubtitle(below);
        if (!cover.isEmpty()) d.setIconUri(new Uri.Builder().scheme("content").authority(COVERS).appendPath(cover).build());
        return new MediaItem(d.build(), opens ? MediaItem.FLAG_BROWSABLE : MediaItem.FLAG_PLAYABLE);
    }

    /* ---- called by Player's session ---- */
    static void tapped(String id) { ask(() -> play(b(id))); }
    static void heard(String words, Bundle x) {
        final Bundle e = x != null ? x : new Bundle();
        ask(() -> said(new byte[][] { b(words), b(e.getString(MediaStore.EXTRA_MEDIA_TITLE)), b(e.getString(MediaStore.EXTRA_MEDIA_ALBUM)), b(e.getString(MediaStore.EXTRA_MEDIA_ARTIST)),
            b(e.getString(MediaStore.EXTRA_MEDIA_GENRE)) }));
    }
    private interface Asked { byte[] now(); }
    private static void ask(Asked what) {
        Player.waits();
        one.execute(() -> {
            final byte[] no = started() ? what.now() : b("Tape Deck didn't start.");
            if (no != null) Player.cant(new String(no, StandardCharsets.UTF_8)); else Player.will();
        });
    }

    /** The covers, each when it is asked for. Only for those whom onGetRoot has let in. */
    public static final class Covers extends ContentProvider {
        @Override public boolean onCreate() { return true; }
        @Override public ParcelFileDescriptor openFile(Uri u, String mode) throws FileNotFoundException {
            final String path = u.getLastPathSegment();
            if (!"r".equals(mode) || path == null || !Deck.runs()) throw new FileNotFoundException();
            try {
                final ParcelFileDescriptor[] p = ParcelFileDescriptor.createPipe();
                pictures.execute(() -> {
                    try (OutputStream o = new ParcelFileDescriptor.AutoCloseOutputStream(p[1])) {
                        final byte[] img = cover(b(path));
                        Bitmap s = img != null ? Player.small(img, 400) : null;         // a car shows them small, and there are many
                        if (s == null) s = Player.cassette();
                        final ByteArrayOutputStream j = new ByteArrayOutputStream();
                        s.compress(Bitmap.CompressFormat.JPEG, 85, j);
                        j.writeTo(o);
                    } catch (IOException e) { /* whoever asked has gone on */ }
                });
                return p[0];
            } catch (IOException e) { throw new FileNotFoundException(); }
        }
        @Override public String getType(Uri u) { return "image/jpeg"; }
        @Override public Cursor query(Uri u, String[] a, String b, String[] c, String d) { return null; }
        @Override public Uri insert(Uri u, ContentValues v) { return null; }
        @Override public int delete(Uri u, String a, String[] b) { return 0; }
        @Override public int update(Uri u, ContentValues v, String a, String[] b) { return 0; }
    }
}
