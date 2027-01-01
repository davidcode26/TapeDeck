package tapedeck;

import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ServiceInfo;
import android.database.Cursor;
import android.net.Uri;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.provider.OpenableColumns;
import android.util.Log;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.text.Normalizer;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.regex.Pattern;

/**
 * Songs from other places, copied into the app's own folder: a folder with all that is in it, or single files, from wherever Android's file picker
 * reaches (the phone, a drive in the plug, OneDrive and its like), and what other apps share or open. As ios/import.m and ios/share.m do it:
 * a file that is there already in the same size is passed over, and of a song that lies elsewhere in the library no second copy is made.
 * A folder is remembered until all of it has been gone through, and goes on when the app is opened again. ../../take.c is its other half.
 */
public final class Import extends Service {
    private static final int SONG = 1, BESIDE = 2;                // take.c, kind(): a song; a cover or lyrics
    static native int kind(byte[] name);
    static native void runs(boolean on);
    static native void say(byte[] line, byte[] brief);            // stays on the screen. null: over
    static native void note(byte[] line);
    static native void look();                                    // the library looks for what is new
    static native void took(byte[][] paths, int asked, boolean play);      // below the app's folder

    static final int FOLDER = 0, FILES = 1, WANTED = 100;         // what the picker is asked for; its answer's number: WANTED + that
    private static final String NEW = ".new", TAG = "TapeDeck";
    private static final long SPARE = 500L << 20;                 // so much stays free on the phone
    private static final int NOTE = 2;
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static Context app;
    private static File docs;
    private static final ArrayDeque<Runnable> jobs = new ArrayDeque<>();
    private static boolean busy;
    private static volatile boolean stop, byHand;
    private static String tells = "";                             // in the notification
    private static Import on;

    /* ---- what comes in, on the main thread ---- */
    static void begin(Context c, File d) {
        app = c;
        docs = d;
        c.getSystemService(NotificationManager.class).createNotificationChannel(new NotificationChannel("import", "Import", NotificationManager.IMPORTANCE_LOW));
        final String s = kept().getString("folder", null);
        if (s != null) folder(Uri.parse(s));
    }
    private static SharedPreferences kept() { return app.getSharedPreferences("import", Context.MODE_PRIVATE); }
    static void pick(Activity a, int what) {
        final Intent i = what == FOLDER ? new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
            : new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*").putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
                .putExtra(Intent.EXTRA_MIME_TYPES, new String[] { "audio/*", "application/ogg", "video/mp4", "application/octet-stream" });       // some places know no better than the last
        try { a.startActivityForResult(i, WANTED + what); }
        catch (RuntimeException e) { Log.w(TAG, "no file picker", e); tell("This phone has no file picker"); }
    }
    static void picked(int what, Intent i) {
        if (what == FOLDER) {
            final Uri u = i.getData();
            if (u == null) return;
            try { app.getContentResolver().takePersistableUriPermission(u, Intent.FLAG_GRANT_READ_URI_PERMISSION); } catch (SecurityException e) { Log.w(TAG, "only this once", e); }
            kept().edit().putString("folder", u.toString()).apply();
            folder(u);
        } else files(uris(i), false);
    }
    /* Shared with Tape Deck, or opened with it: one song that is opened is played */
    static void sent(Intent i) {
        final String a = i.getAction();
        final String said = Intent.ACTION_SEND.equals(a) ? i.getStringExtra(Intent.EXTRA_TEXT) : null;
        if (said != null && !i.hasExtra(Intent.EXTRA_STREAM)) {                       // a link, perhaps with words around it
            final java.util.regex.Matcher m = Pattern.compile("https?://\\S+").matcher(said);
            if (m.find()) { final String link = m.group(); job(() -> new Run().link(link)); } else tell("There is no link to a song in that");
            return;
        }
        if (Intent.ACTION_VIEW.equals(a) || Intent.ACTION_SEND.equals(a) || Intent.ACTION_SEND_MULTIPLE.equals(a)) files(uris(i), Intent.ACTION_VIEW.equals(a));
    }
    @SuppressWarnings("deprecation")
    private static List<Uri> uris(Intent i) {
        final List<Uri> all = new ArrayList<>();
        if (i.getData() != null) all.add(i.getData());
        if (i.getClipData() != null) for (int k = 0; k < i.getClipData().getItemCount(); k++) { final Uri u = i.getClipData().getItemAt(k).getUri(); if (u != null && !all.contains(u)) all.add(u); }
        try {
            if (Intent.ACTION_SEND_MULTIPLE.equals(i.getAction())) { final List<Uri> l = i.getParcelableArrayListExtra(Intent.EXTRA_STREAM); if (l != null) for (Uri u : l) if (u != null && !all.contains(u)) all.add(u); }
            else if (Intent.ACTION_SEND.equals(i.getAction())) { final Uri u = i.getParcelableExtra(Intent.EXTRA_STREAM); if (u != null && !all.contains(u)) all.add(u); }
        } catch (RuntimeException e) { Log.w(TAG, "what was sent can't be read", e); }
        /* only what another app lends: with a path of our own, one could have the app hand out its private files */
        all.removeIf(u -> !ContentResolver.SCHEME_CONTENT.equals(u.getScheme()));
        return all;
    }

    private static void folder(Uri u) { job(() -> new Run().folder(u)); }
    private static void files(List<Uri> u, boolean play) { if (!u.isEmpty()) job(() -> new Run().files(u, play)); }
    private static void job(Runnable r) { main.post(() -> { jobs.add(r); next(); }); }
    private static void next() {
        if (busy || jobs.isEmpty()) return;
        final Runnable r = jobs.poll();
        busy = true;
        stop = byHand = false;
        runs(true);
        /* a service in the foreground: Android would stop the app soon after it leaves the screen */
        try { app.startForegroundService(new Intent(app, Import.class)); } catch (RuntimeException e) { Log.w(TAG, "the import only goes on while Tape Deck is on the screen", e); }
        new Thread(() -> {
            try { r.run(); } catch (Throwable e) {        // and not again at every start
                Log.e(TAG, "import", e);
                kept().edit().remove("folder").apply();
                tell("The import stopped: something went wrong");
            }
            main.post(() -> { busy = false; runs(false); say(null, null); if (on != null && jobs.isEmpty()) on.end(); next(); });
        }, "import").start();
    }
    /* The button, and the X beside what is said: from take.c, on any thread. For good: the folder is forgotten */
    static void stop() {
        main.post(() -> { if (!busy || stop) return; byHand = stop = true; jobs.clear(); kept().edit().remove("folder").apply(); tell("Stopping the import\u2026"); });
    }

    /* ---- the service ---- */
    @Override public IBinder onBind(Intent i) { return null; }
    @Override public void onCreate() { on = this; }
    @Override public int onStartCommand(Intent i, int flags, int start) {
        startForeground(NOTE, notification(), ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        if (!busy) end();
        return START_NOT_STICKY;
    }
    private void end() { stopForeground(STOP_FOREGROUND_REMOVE); stopSelf(); }
    @Override public void onDestroy() { if (on == this) on = null; }
    /* Android lets such a service run for six hours a day (from 15 on): the rest when the app is opened again */
    @Override public void onTimeout(int start, int type) { stop = true; end(); }
    private static Notification notification() {
        return new Notification.Builder(app, "import").setSmallIcon(app.getResources().getIdentifier("tape", "drawable", "local.tapedeck.android"))
            .setContentTitle("Importing songs").setContentText(tells).setOngoing(true).setShowWhen(false)
            .setContentIntent(PendingIntent.getActivity(app, 0, new Intent(app, Deck.class), PendingIntent.FLAG_IMMUTABLE)).build();
    }

    private static byte[] utf(String s) { return s.getBytes(StandardCharsets.UTF_8); }
    static void tell(String s) { Log.i(TAG, "import: " + s); note(utf(s)); }
    private static String songs(int n) { return n == 1 ? "1 song" : n + " songs"; }

    /** One run through a folder, or through some files. On its own thread. */
    private static final class Run {
        private static final int TRIES = 4;
        private static final class Item {
            final Uri uri; final String id, to; final long size; final int depth;      // id: of a folder; to: below the app's folder
            Item(Uri u, String i, String t, long s, int d) { uri = u; id = i; to = t; size = s; depth = d; }
        }
        private static final class Full extends IOException { }
        private final ContentResolver from = app.getContentResolver();
        private final Map<Long, List<String>> have = new HashMap<>();
        private List<Item> aside = new ArrayList<>();                                  // couldn't be fetched
        private Uri tree;
        private int came, there, twice, row, wait = 30;
        private long bytes, said, looked = now();
        private boolean fresh;

        private static long now() { return android.os.SystemClock.elapsedRealtime(); }

        void folder(Uri u) {
            tree = u;
            final String root;
            String name = null;
            try { root = DocumentsContract.getTreeDocumentId(u); } catch (RuntimeException e) { forget(); tell("That folder can't be read"); return; }
            try (Cursor c = from.query(DocumentsContract.buildDocumentUriUsingTree(u, root), new String[] { Document.COLUMN_DISPLAY_NAME }, null, null, null)) { if (c != null && c.moveToFirst()) name = c.getString(0); }
            catch (SecurityException e) { forget(); tell("Android no longer lets Tape Deck into that folder. Import it again"); return; }
            catch (RuntimeException e) { Log.w(TAG, "the folder's name", e); }
            name = name(name != null ? name : "Imported");
            progress(true, 0);
            list(docs, "");
            boolean all;
            String full = null;
            try {
                all = walk(new Item(null, root, name, 0, 0));
                for (int round = 0; all && !aside.isEmpty() && round < TRIES; round++) {       // what its place couldn't give: again after 1, 2, 4 and 8 minutes
                    final List<Item> these = aside;
                    aside = new ArrayList<>();
                    row = 0;
                    if (!nap(60 << round, these.size() == 1 ? "1 file couldn't be fetched yet" : these.size() + " files couldn't be fetched yet")) { aside = these; all = false; break; }
                    for (Item i : these) if (!(all = i.id != null ? walk(i) : take(i) != null || !stop)) break;
                    if (aside.size() >= these.size() && round > 0) break;
                }
            } catch (Full e) { all = false; full = "The import stopped: the phone is full"; }
            final boolean complete = all && (aside.isEmpty() || came == 0);                    // what is left then never comes
            if (complete) forget();
            look();
            if (full != null) tell(full);
            else if (!all) tell(byHand ? "The import stopped" : "The import stopped. It goes on when Tape Deck is opened again");
            else tell("Imported \"" + name + "\": " + songs(came).replace(" song", " new song") + size() + (twice + there > 0 ? ", " + (twice + there) + " here already" : "")
                + (aside.isEmpty() ? "" : ". " + aside.size() + " files couldn't be fetched" + (complete ? "" : ". They are tried again when Tape Deck is opened")));
        }
        private String size() { return bytes < 100_000_000 ? "" : String.format(java.util.Locale.ROOT, ", %.1f GB", bytes / 1e9); }
        private void forget() { if (tree != null && tree.toString().equals(kept().getString("folder", null))) kept().edit().remove("folder").apply(); }

        void files(List<Uri> uris, boolean play) {
            progress(true, 0);
            list(docs, "");
            final List<byte[]> got = new ArrayList<>();
            String full = null;
            try {
                for (Uri u : uris) {
                    String name = null;
                    long size = -1;
                    try (Cursor c = from.query(u, new String[] { OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE }, null, null, null)) {
                        if (c != null && c.moveToFirst()) { name = c.getString(0); if (!c.isNull(1)) size = c.getLong(1); }
                    } catch (RuntimeException e) { Log.w(TAG, "a file's name", e); }
                    if (name == null) name = u.getLastPathSegment();
                    name = typed(name(name != null ? name : "song"), u);
                    if (kind(utf(name)) != SONG) continue;
                    final String is = take(new Item(u, null, free(NEW, name), size, 0));
                    if (stop) break;
                    if (is != null) got.add(utf(is));
                }
            } catch (Full e) { full = "The import stopped: the phone is full"; }
            took(got.toArray(new byte[0][]), uris.size(), play && uris.size() == 1);
            if (full != null) tell(full);
        }
        /* A link that another app shared: the song it leads to, if that needs no sign-in. Many cloud drives show a page, and give the file itself
         * if they are asked so. As ios/sent.m */
        void link(String link) {
            tell("Fetching what the link leads to");
            list(docs, "");                                                            // first: it clears away what an import left half done
            String why;
            try { why = fetch(link, false); } catch (Full e) { why = "The import stopped: the phone is full"; }
            catch (IOException | RuntimeException e) { Log.w(TAG, "the link: " + e.getClass().getSimpleName()); why = "The link can't be reached"; }       // never the address: whoever has it has the song
            if (why != null && !stop) tell(why);
        }
        private String fetch(String link, boolean again) throws IOException {
            final java.net.HttpURLConnection c = (java.net.HttpURLConnection) new java.net.URL(link).openConnection();
            c.setConnectTimeout(15_000);
            c.setReadTimeout(20_000);
            try {
                final int code = c.getResponseCode();
                final String type = c.getContentType() == null ? "" : c.getContentType().split(";")[0].trim().toLowerCase(java.util.Locale.ROOT);
                if (code != 200) return code == 401 || code == 403 ? "That link needs a sign-in" : "There is nothing at that link";
                if (type.equals("text/html")) {
                    if (again) return "That link leads to a page, not to a song";
                    final Uri u = Uri.parse(link);
                    final Uri.Builder b = u.buildUpon().clearQuery();
                    for (String k : u.getQueryParameterNames()) if (!k.equals("dl") && !k.equals("download")) for (String v : u.getQueryParameters(k)) b.appendQueryParameter(k, v);
                    return fetch(b.appendQueryParameter("dl", "1").appendQueryParameter("download", "1").build().toString(), true);
                }
                String name = android.webkit.URLUtil.guessFileName(c.getURL().toString(), c.getHeaderField("Content-Disposition"), type);
                name = name(name);
                if (kind(utf(name)) != SONG) { final String e = ending(type); if (e == null) return "That link leads to a page, not to a song"; name = (name.lastIndexOf('.') > 0 ? name.substring(0, name.lastIndexOf('.')) : name) + "." + e; }
                final long size = c.getContentLengthLong();
                if (docs.getUsableSpace() < Math.max(size, 0) + SPARE) throw new Full();
                final String to = free(NEW, name);
                final File f = new File(docs, to), part = new File(docs, NEW + "/.import-" + Long.toHexString(System.nanoTime()));
                part.getParentFile().mkdirs();
                long n = 0;
                try (InputStream in = c.getInputStream(); OutputStream out = new FileOutputStream(part)) {
                    final byte[] b = new byte[256 << 10];
                    for (int k; !stop && (k = in.read(b)) > 0; n += k) { out.write(b, 0, k); if (docs.getUsableSpace() < SPARE) throw new Full(); }
                    if (stop || n == 0 || (size > 0 && n < size)) throw new IOException("it ended too soon");
                } catch (IOException e) { part.delete(); throw e; }
                final String is = same(part, n);
                if (is != null) part.delete(); else if (!part.renameTo(f)) { part.delete(); return "There is no room for that song"; }
                took(new byte[][] { utf(is != null ? is : to) }, 1, true);
                return null;
            } finally { c.disconnect(); }
        }
        private static String ending(String type) {
            switch (type) {
            case "audio/mpeg": case "audio/mp3": return "mp3";
            case "audio/mp4": case "audio/x-m4a": case "audio/m4a": return "m4a";
            case "audio/flac": case "audio/x-flac": return "flac";
            case "audio/wav": case "audio/x-wav": case "audio/wave": case "audio/vnd.wave": return "wav";
            case "audio/ogg": return "ogg";
            case "audio/opus": return "opus";
            case "audio/aiff": case "audio/x-aiff": return "aiff";
            case "audio/x-ms-wma": return "wma";
            default: return null;
            }
        }
        /* Some apps give a song without its ending: then its type says what it is */
        private String typed(String name, Uri u) {
            if (kind(utf(name)) == SONG) return name;
            final String t = from.getType(u), e = t != null ? android.webkit.MimeTypeMap.getSingleton().getExtensionFromMimeType(t) : null;
            return e != null ? name + "." + e : name;
        }
        /* Single files wait out of the library's sight until take.c has read where they belong. Two of one name: "name 2.mp3" */
        private static String free(String dir, String name) {
            for (int i = 1; i < 1000; i++) {
                final int dot = name.lastIndexOf('.');
                final String n = dir + "/" + (i == 1 ? name : name.substring(0, dot) + " " + i + name.substring(dot));
                final File f = new File(docs, n);
                if (!f.exists()) return n;
            }
            return dir + "/" + System.nanoTime() + name;
        }

        /* ---- a folder ---- its place is asked for the list, which may have to come over the network. false: stop */
        private boolean walk(Item dir) throws Full {
            final List<Item> songs = new ArrayList<>(), beside = new ArrayList<>(), dirs = new ArrayList<>();
            final Uri in = DocumentsContract.buildChildDocumentsUriUsingTree(tree, dir.id);
            final String[] what = { Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE };
            for (int tries = 0; ; tries++) {
                songs.clear(); beside.clear(); dirs.clear();
                boolean more;
                try (Cursor c = from.query(in, what, null, null, null)) {
                    if (c == null) throw new IllegalStateException("no list");
                    more = c.getExtras() != null && c.getExtras().getBoolean(DocumentsContract.EXTRA_LOADING);         // it is still being fetched
                    while (!more && c.moveToNext()) {
                        final String id = c.getString(0), n = c.getString(1) != null ? name(c.getString(1)) : "";
                        if (id == null || n.isEmpty() || n.startsWith(".")) continue;
                        final String to = dir.to + "/" + n;
                        if (Document.MIME_TYPE_DIR.equals(c.getString(2))) { if (dir.depth < 16) dirs.add(new Item(null, id, to, 0, dir.depth + 1)); continue; }
                        final int k = kind(utf(n));
                        if (k != 0 && (c.isNull(3) || c.getLong(3) != 0)) (k == SONG ? songs : beside).add(new Item(DocumentsContract.buildDocumentUriUsingTree(tree, id), null, to, c.isNull(3) ? -1 : c.getLong(3), 0));
                    }
                } catch (RuntimeException e) {
                    Log.w(TAG, "a folder can't be read", e);
                    return !stop && failed(dir);
                }
                if (!more) break;
                if (tries > 120) { Log.w(TAG, "a folder's list doesn't come"); return failed(dir); }
                if (!sleep(500)) return false;
            }
            row = 0;
            for (List<Item> l : List.of(songs, beside, dirs)) Collections.sort(l, (a, b) -> a.to.compareTo(b.to));
            final HashSet<String> elsewhere = new HashSet<>();                 // songs of this folder that lie in another here already
            boolean some = false;
            for (Item i : songs) {
                final String is = take(i);
                if (stop) return false;
                if (is != null && !is.equals(i.to)) elsewhere.add(bare(i.to)); else some = true;
            }
            for (Item i : beside) {                                            // covers and lyrics: only with songs that came here
                if (songs.isEmpty() || (i.to.toLowerCase(java.util.Locale.ROOT).endsWith(".lrc") ? elsewhere.contains(bare(i.to)) : !some)) continue;
                take(i);
                if (stop) return false;
            }
            for (Item d : dirs) if (stop || !walk(d)) return false;
            return true;
        }
        private static String bare(String p) { final int d = p.lastIndexOf('.'); return d > p.lastIndexOf('/') ? p.substring(0, d) : p; }

        /* ---- a file ---- where it is now. null: it couldn't be had, and is set aside */
        private String take(Item i) throws Full {
            progress(false, 0);
            final boolean song = kind(utf(i.to)) == SONG;
            final File to = new File(docs, i.to), dir = to.getParentFile();
            if (to.isFile() && (i.size < 0 || to.length() == i.size)) { if (song) there++; return i.to; }
            if (i.size > 0 && !to.exists()) { final String is = like(i.to, i.size); if (is != null) { if (song) twice++; return is; } }
            if (docs.getUsableSpace() < Math.max(i.size, 0) + SPARE) throw new Full();
            final boolean made = !dir.exists();
            dir.mkdirs();
            final File part = new File(dir, ".import-" + Long.toHexString(System.nanoTime()));
            long n = 0;
            String why = null;
            try (InputStream in = from.openInputStream(i.uri); OutputStream out = new FileOutputStream(part)) {
                if (in == null) throw new IOException("nothing there");
                final byte[] b = new byte[256 << 10];
                for (int k; !stop && (k = in.read(b)) > 0; n += k) { out.write(b, 0, k); progress(false, 0); }
                if (i.size > 0 && n < i.size) why = "it ended too soon";
                else if (n == 0) why = "it is empty";
            } catch (IOException | RuntimeException e) { why = String.valueOf(e); }
            if (stop || why != null) {
                part.delete();
                if (made) dir.delete();                                        // only if nothing is in it
                if (!stop) { Log.w(TAG, "a file couldn't be fetched: " + why); failed(i); }
                return null;
            }
            final String is = song && !to.exists() ? same(part, n) : null;
            if (is != null) { part.delete(); if (made) dir.delete(); twice++; row = 0; return is; }
            if (!part.renameTo(to)) { part.delete(); failed(i); return null; }
            add(i.to, n);
            row = 0;
            wait = 30;
            bytes += n;
            if (song) { came++; fresh = true; if (now() - looked > 120_000) see(); }       // what has come is in the library within two minutes
            return i.to;
        }
        private void see() { fresh = false; looked = now(); look(); }

        /* Set aside, and on with the others. Eight in a row: its place is away, and the import waits, each time twice as long. false: stop */
        private boolean failed(Item i) {
            aside.add(i);
            if (++row < 8) return true;
            final int s = wait;
            wait = Math.min(wait * 2, 900);
            row = 0;
            return nap(s, "The import waits: the files can't be fetched now");
        }
        private boolean nap(int s, String why) {
            if (fresh) see();
            tell(why + ". It tries again in " + (s < 120 ? s + " seconds" : (s + 30) / 60 + " minutes"));
            for (final long end = now() + s * 1000L; now() < end; ) { if (!sleep(500)) return false; progress(false, (int)((end - now()) / 1000) + 1); }
            return true;
        }
        private static boolean sleep(int ms) { try { Thread.sleep(ms); } catch (InterruptedException e) { return false; } return !stop; }

        private void progress(boolean now, int nap) {
            if (!now && now() - said < 1000) return;
            said = now();
            final String in = nap < 120 ? nap + " s" : (nap + 30) / 60 + " min", n = came + " new, " + (there + twice) + " here already" + (aside.isEmpty() ? "" : ", " + aside.size() + " to retry");
            say(utf((nap > 0 ? "Import waits, next try in " + in + ". " : "Import: ") + n), utf(nap > 0 ? "Import: retry in " + in : "Import: " + came + " new songs"));
            main.post(() -> { tells = n; if (on != null && busy) app.getSystemService(NotificationManager.class).notify(NOTE, notification()); });
        }

        /* ---- what is here already ---- by length, as few files have the same (ios/have.m) */
        private void list(File d, String at) {
            final File[] in = d.listFiles();
            if (in != null) for (File f : in) {
                final String n = f.getName();
                if (n.startsWith(".import-") || at.equals(NEW + "/")) f.delete();                      // the app was stopped in the middle of it
                else if (f.isDirectory()) list(f, at + n + "/");
                else if (kind(utf(n)) != 0) add(at + n, f.length());
            }
        }
        private void add(String p, long size) { have.computeIfAbsent(size, k -> new ArrayList<>()).add(p); }
        private static final Pattern DULL = Pattern.compile("^(\\W|\\d|_|track|titel|title|audio|piste|pista|unknown|artist|cd|disc)*$", Pattern.CASE_INSENSITIVE);
        /* One of that length and name, in whatever folder. Names that many albums have, and covers, must lie in folders of the same names, too */
        private String like(String p, long size) {
            final String[] want = p.split("/");
            final String n = want[want.length - 1];
            final int k = kind(utf(n)) == SONG && !DULL.matcher(bare(n)).matches() ? 1 : 3;
            if (want.length < k) return null;
            for (String h : have.getOrDefault(size, List.of())) {
                final String[] is = h.split("/");
                boolean same = is.length >= k;
                for (int i = 1; same && i <= k; i++) same = is[is.length - i].equals(want[want.length - i]);
                if (same && new File(docs, h).length() == size) return h;
            }
            return null;
        }
        private String same(File f, long size) {
            for (String h : have.getOrDefault(size, List.of())) {
                final File o = new File(docs, h);
                if (o.length() != size) continue;
                try (InputStream a = new FileInputStream(f); InputStream b = new FileInputStream(o)) {
                    final byte[] x = new byte[64 << 10], y = new byte[64 << 10];
                    boolean eq = true;
                    for (int n; eq && (n = a.readNBytes(x, 0, x.length)) > 0; ) eq = b.readNBytes(y, 0, n) == n && java.util.Arrays.equals(java.util.Arrays.copyOf(x, n), java.util.Arrays.copyOf(y, n));
                    if (eq) return h;
                } catch (IOException e) { Log.w(TAG, "can't be compared", e); }
            }
            return null;
        }
        /* A name as a file can have it here: from elsewhere it may be anything, also "../x", and Android's shared storage refuses some signs */
        private static String name(String n) {
            n = Normalizer.normalize(n, Normalizer.Form.NFC).replaceAll("[/\\\\:*?\"<>|\\x00-\\x1f]", "_");
            if (n.equals(".") || n.equals("..")) n = "_";
            while (utf(n).length > 200) {                                      // 255 are allowed; the ending stays
                final int d = n.lastIndexOf('.'), cut = d > 0 && n.length() - d < 8 ? d : n.length();
                n = n.substring(0, n.offsetByCodePoints(cut, -1)) + n.substring(cut);
            }
            return n;
        }
    }
}
