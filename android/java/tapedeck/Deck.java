package tapedeck;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.SearchManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.res.AssetManager;
import android.graphics.Insets;
import android.media.AudioManager;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.FileUtils;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.provider.MediaStore;
import android.provider.Settings;
import android.text.InputType;
import android.util.Log;
import android.view.Choreographer;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.window.OnBackInvokedDispatcher;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.TimeZone;

/** The window: what Android only gives to Java. All else is in ../../screen.c. Everything here is the main thread's. */
public final class Deck extends Activity {
    static { System.loadLibrary("tapedeck"); }

    static native void open(String home, String docs, boolean fresh, String zone, int[] minutes, long t);
    static native void folder(String dir);                         // the phone's Music folder, to play from; null: not
    private static native void called(byte[] name);                // the phone's own name, in UTF-8
    static native void zone(String zone, int[] minutes, long t);
    static native void size(int w, int h, int left, int top, int right, int bottom, int keys, boolean big);
    static native void surface(Surface s);
    static native void frame();
    static native void touch(int what, float x, float y);         // 1: down, 0: up, -1: Android took it over
    static native boolean field(float x, float y);                // it is on what is typed into
    static native void key(int c);
    static native boolean back();
    static native void away(boolean away);

    private static final int KEYS = 1, SECRET = 2, CAPITAL = 4;   // mac.h, OWN_...
    private static final int BACK = 8, ENTER = 13, LEFT = 14, RIGHT = 15, DEL = 16, ESC = 27;
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static Deck on;                                       // the one there is
    private static boolean opened, ready, upright = true;         // the process's, as the deck is: a window may come again
    private static int keys;
    private Screen screen;
    private boolean seen;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        on = this;
        getWindow().setDecorFitsSystemWindows(false);
        setVolumeControlStream(AudioManager.STREAM_MUSIC);
        screen = new Screen(this);
        setContentView(screen);
        if (Build.VERSION.SDK_INT >= 33) getOnBackInvokedDispatcher().registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::goBack);
        turned();
        if (b == null) came(getIntent());
        start(getApplicationContext());
    }
    /* Also without a window, when the car asks for the library (Car.java) */
    static void start(Context c) { if (!opened) { opened = true; Player.begin(c); Net.begin(c); begin(c); } }
    @Override protected void onDestroy() { if (on == this) on = null; super.onDestroy(); }
    @Override protected void onStart() { super.onStart(); seen = true; if (ready) { away(false); lookAtZone(); } Hear.seen(true); Choreographer.getInstance().postFrameCallback(screen); }
    @Override protected void onStop() { super.onStop(); seen = false; if (ready) away(true); Hear.seen(false); }
    @Override public void onBackPressed() { goBack(); }           // before Android 13
    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); came(i); }
    /* what another app shared or opened: taken in once the deck is there */
    private static Intent waits;
    private static void came(Intent i) {
        if (i == null || (i.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0) return;      // from the list of apps, it has been taken in already
        if (!ready) { waits = i; return; }
        if (MediaStore.INTENT_ACTION_MEDIA_PLAY_FROM_SEARCH.equals(i.getAction())) { Car.heard(i.getStringExtra(SearchManager.QUERY), i.getExtras()); return; }
        if (i.getData() != null && "tapedeck".equals(i.getData().getScheme())) invite(i.getDataString(), 0); else Import.sent(i);
    }
    /* A link to a group: it may come from anywhere, so only the user joins */
    static native void sees(boolean camera);
    static native boolean runs();
    static native String invited(String link);
    static native boolean grouped();
    static native void join(String code);
    private static void invite(String link, int tries) {
        if (!runs()) { if (tries < 200) main.postDelayed(() -> invite(link, tries + 1), 100); return; }
        final String code = invited(link);
        if (code == null || on == null) return;
        new AlertDialog.Builder(on, android.R.style.Theme_DeviceDefault_Dialog_Alert).setTitle("Join this Tape Deck group?")
            .setMessage(code + "\n\nIts Tape Decks will get this phone's listening history, and it gets theirs. Only join if the code is from one of yours."
                + (grouped() ? " This phone leaves the group it is in." : ""))
            .setNegativeButton(android.R.string.cancel, null).setPositiveButton("Join", (d, w) -> join(code)).show();
    }
    static void scan(int x) { main.post(() -> { if (on != null) on.startActivity(new Intent(on, Scan.class)); }); }
    @Override protected void onActivityResult(int what, int how, Intent i) {
        super.onActivityResult(what, how, i);
        if (how == RESULT_OK && i != null && what >= Import.WANTED) Import.picked(what - Import.WANTED, i);
    }
    static void pick(int what) { main.post(() -> { if (on != null) Import.pick(on, what); }); }
    private void goBack() { if (!ready || !back()) moveTaskToBack(true); }

    /* ---- the phone's own Music folder ---- */
    private static final String AUDIO = Build.VERSION.SDK_INT >= 33 ? "android.permission.READ_MEDIA_AUDIO" : "android.permission.READ_EXTERNAL_STORAGE";
    private static final int MAY_READ = 50;
    private static boolean may(Context c) { return c.checkSelfPermission(AUDIO) == PackageManager.PERMISSION_GRANTED; }
    private static android.content.SharedPreferences kept(Context c) { return c.getSharedPreferences("deck", Context.MODE_PRIVATE); }
    static void music(int want) {
        main.post(() -> {
            if (on == null) return;
            if (want != 0 && !may(on)) on.requestPermissions(new String[] { AUDIO }, MAY_READ); else musicIs(on, want != 0);
        });
    }
    private static void musicIs(Context c, boolean yes) { kept(c).edit().putBoolean("music", yes).apply(); folder(yes ? phones() : null); }
    @SuppressWarnings("deprecation")
    private static String phones() { return Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_MUSIC).getPath(); }
    /* ---- the microphone, for the ear ---- */
    private static final String MIC = "android.permission.RECORD_AUDIO";
    private static final int MAY_HEAR = 51;
    private static native void micMay(boolean yes);
    static void mic(int x) {
        main.post(() -> {
            if (on == null) { micMay(false); return; }
            if (on.checkSelfPermission(MIC) == PackageManager.PERMISSION_GRANTED) micMay(true); else on.requestPermissions(new String[] { MIC }, MAY_HEAR);
        });
    }
    @Override public void onRequestPermissionsResult(int what, String[] asked, int[] said) {
        if (what == MAY_HEAR) { micMay(said.length > 0 && said[0] == PackageManager.PERMISSION_GRANTED); return; }      // none: put away without an answer
        if (what != MAY_READ || said.length == 0) return;             // none: put away without an answer
        if (may(this)) musicIs(this, true); else Import.tell("Tape Deck may not read the phone's music: see its permissions in Android's settings");
    }

    /* ---- listening to what songs sound like: hearing.c ---- */
    private static native void power(boolean plugged, boolean may);      // may: not hot, not saving power
    private static native void assets(AssetManager a);
    private static PowerManager warmth;
    /* How near the phone is to slowing down much, 10 s from now, 1: there; 10 more if it slows down a little already. It doesn't say: -1, or -2. Called by screen.c, on any thread */
    static float heat() {
        if (warmth == null) return -1;
        final boolean light = warmth.getCurrentThermalStatus() >= PowerManager.THERMAL_STATUS_LIGHT;
        final float h = warmth.getThermalHeadroom(10);
        return Float.isNaN(h) ? light ? -2 : -1 : Math.max(h, 0) + (light ? 10 : 0);
    }
    private static void hears(Context c) {
        try { c.getAssets().openFd("ear8.net").close(); } catch (IOException e) { return; }      // built without the model
        assets(c.getAssets());
        final PowerManager p = warmth = c.getSystemService(PowerManager.class);
        final BroadcastReceiver r = new BroadcastReceiver() { @Override public void onReceive(Context x, Intent i) { look(c, p); } };
        final IntentFilter f = new IntentFilter(Intent.ACTION_POWER_CONNECTED);
        f.addAction(Intent.ACTION_POWER_DISCONNECTED);
        f.addAction(PowerManager.ACTION_POWER_SAVE_MODE_CHANGED);
        c.registerReceiver(r, f);
        p.addThermalStatusListener(s -> look(c, p));
        look(c, p);
        Hear.begin(c);
    }
    private static void look(Context c, PowerManager p) {
        final Intent b = c.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        power(b != null && b.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0, !p.isPowerSaveMode() && p.getCurrentThermalStatus() <= PowerManager.THERMAL_STATUS_LIGHT);
    }

    /* ---- start ---- */
    private static void begin(Context c) {
        final File home = new File(c.getFilesDir(), "deck"), shared = c.getExternalFilesDir(null), docs = shared != null ? shared : new File(c.getFilesDir(), "songs");
        final boolean fresh = !new File(home, "card").exists();
        new Thread(() -> {                                        // the first time, the songs that come with the app
            home.mkdirs();
            try { if (fresh) for (String d : new String[] { "Demo Songs", "Soundscapes" }) copy(c.getAssets(), d, new File(docs, d)); }
            catch (IOException e) { Log.w("TapeDeck", "the first songs", e); }
            for (String d : new String[] { "Recordings", "Tapes" }) new File(docs, d).mkdirs();
            main.post(() -> {
                final long t = System.currentTimeMillis() / 1000;
                if (may(c) && kept(c).getBoolean("music", false)) folder(phones());
                final String called = Settings.Global.getString(c.getContentResolver(), Settings.Global.DEVICE_NAME);
                called((called != null ? called : Build.MODEL).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                open(home.getPath(), docs.getPath(), fresh, TimeZone.getDefault().getID(), minutes(t), t);
                ready = true;
                Import.begin(c, docs);
                sees(Scan.can(c));
                hears(c);
                if (waits != null) { final Intent i = waits; waits = null; came(i); }
                if (on != null) { if (on.screen.shown != null) surface(on.screen.shown); away(!on.seen); on.screen.measure(); }
                else {                                            // no window yet: it is going to be as large as the display
                    final android.view.WindowMetrics m = c.getSystemService(android.view.WindowManager.class).getMaximumWindowMetrics();
                    final Insets e = m.getWindowInsets().getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                    final int w = m.getBounds().width(), h = m.getBounds().height();
                    size(Math.min(w, h), Math.max(w, h), 0, Math.max(e.top, Math.max(e.left, e.right)), 0, e.bottom, 0, c.getResources().getConfiguration().smallestScreenWidthDp >= 600);
                    away(true);
                }
            });
        }, "first songs").start();
    }
    private static void copy(AssetManager a, String from, File to) throws IOException {
        final String[] in = a.list(from);
        if (in == null || in.length == 0) {
            try (InputStream i = a.open(from); OutputStream o = new FileOutputStream(to)) { FileUtils.copy(i, o); }
            return;
        }
        to.mkdirs();
        for (String f : in) copy(a, from + "/" + f, new File(to, f));
    }
    /* What the clocks here are ahead of Greenwich, on each day of a year: the deck knows zones by such a table if not by their name */
    private static int[] minutes(long t) {
        final int[] m = new int[366];
        for (int d = 0; d < m.length; d++) m[d] = TimeZone.getDefault().getOffset((t + d * 86400L) * 1000) / 60000;
        return m;
    }
    private static void lookAtZone() { final long t = System.currentTimeMillis() / 1000; zone(TimeZone.getDefault().getID(), minutes(t), t); }

    /* ---- called by screen.c, on any thread ---- */
    static void turn(int up) { main.post(() -> { upright = up != 0; if (on != null) on.turned(); }); }
    static void keys(int want) { main.post(() -> { keys = want; if (on != null) on.screen.keys(); }); }
    static void air(int on) { Net.uses(on != 0); }
    static void rests(int yes) { Net.rests(yes != 0); }
    static void page(int guide) {
        main.post(() -> {
            if (on == null) return;
            try { on.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(guide != 0 ? "https://davidcode26.github.io/TapeDeck" : "https://github.com/davidcode26/TapeDeck"))); }
            catch (RuntimeException e) { Log.w("TapeDeck", "no browser", e); }
        });
    }
    /* Lying, the deck has the whole screen. Upright, Android's bars are where the deck isn't */
    private void turned() {
        setRequestedOrientation(upright ? ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT : ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        final WindowInsetsController c = getWindow().getDecorView().getWindowInsetsController();
        if (c != null) {
            c.setSystemBarsAppearance(0, WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS);
            c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            if (upright) c.show(WindowInsets.Type.systemBars()); else c.hide(WindowInsets.Type.systemBars());
        }
        screen.measure();
    }

    private static final class Screen extends SurfaceView implements SurfaceHolder.Callback, Choreographer.FrameCallback {
        private final Deck deck;
        Surface shown;
        private int finger = -1;
        private long last;

        Screen(Deck d) {
            super(d);
            deck = d;
            setFocusableInTouchMode(true);
            setDefaultFocusHighlightEnabled(false);               // else the whole picture gets lighter after a key
            getHolder().addCallback(this);
        }
        @Override public void surfaceCreated(SurfaceHolder h) { shown = h.getSurface(); if (ready) surface(shown); }
        @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int hh) { measure(); }
        @Override public void surfaceDestroyed(SurfaceHolder h) { shown = null; if (ready) surface(null); }
        @Override public WindowInsets onApplyWindowInsets(WindowInsets i) { measure(); return i; }
        @Override protected void onSizeChanged(int w, int h, int ow, int oh) { super.onSizeChanged(w, h, ow, oh); post(this::measure); }
        void measure() {
            final WindowInsets i = getRootWindowInsets();
            if (!ready || i == null || getWidth() == 0) return;
            final Insets edge = i.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout()), typed = i.getInsets(WindowInsets.Type.ime());
            size(getWidth(), getHeight(), edge.left, edge.top, edge.right, edge.bottom, typed.bottom, getResources().getConfiguration().smallestScreenWidthDp >= 600);
        }
        /* 60 pictures a second, also on a display that shows 120 */
        @Override public void doFrame(long t) {
            if (!deck.seen) return;
            Choreographer.getInstance().postFrameCallback(this);
            if (!ready || t - last < 12_000_000) return;
            last = t;
            frame();
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            if (!ready) return true;
            final int i = e.getActionIndex();
            switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: finger = e.getPointerId(0); touch(1, e.getX(), e.getY()); break;
            case MotionEvent.ACTION_MOVE: { final int f = e.findPointerIndex(finger); if (f >= 0) touch(1, e.getX(f), e.getY(f)); break; }
            case MotionEvent.ACTION_POINTER_UP: if (e.getPointerId(i) == finger) { touch(0, e.getX(i), e.getY(i)); finger = -1; } break;
            case MotionEvent.ACTION_UP:
                if (finger >= 0) touch(0, e.getX(), e.getY());
                finger = -1;                                      // Back puts the keyboard away without telling: a tap on the field brings it again
                if (keys != 0 && field(e.getX(), e.getY())) deck.getSystemService(InputMethodManager.class).showSoftInput(this, 0);
                break;
            case MotionEvent.ACTION_CANCEL: touch(-1, 0, 0); finger = -1; break;
            default: break;
            }
            return true;
        }

        /* ---- the keyboard ---- the deck's own field takes what is typed; Android's side of it stays empty */
        void keys() {
            final InputMethodManager m = deck.getSystemService(InputMethodManager.class);
            if (keys == 0) { m.hideSoftInputFromWindow(getWindowToken(), 0); return; }
            requestFocus();
            m.restartInput(this);
            m.showSoftInput(this, 0);
        }
        @Override public boolean onCheckIsTextEditor() { return keys != 0; }
        @Override public InputConnection onCreateInputConnection(EditorInfo o) {
            if (keys == 0) return null;
            o.inputType = InputType.TYPE_CLASS_TEXT | ((keys & SECRET) != 0 ? InputType.TYPE_TEXT_VARIATION_PASSWORD : InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS)
                | ((keys & CAPITAL) != 0 ? InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS : 0);
            o.imeOptions = EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
            return new Typing(this);
        }
        @Override public boolean onKeyDown(int code, KeyEvent e) {            // a real keyboard, and what some of the others send
            if (!ready || keys == 0) return super.onKeyDown(code, e);
            final int c = code == KeyEvent.KEYCODE_DEL ? BACK : code == KeyEvent.KEYCODE_FORWARD_DEL ? DEL : code == KeyEvent.KEYCODE_ENTER ? ENTER : code == KeyEvent.KEYCODE_ESCAPE ? ESC
                : code == KeyEvent.KEYCODE_DPAD_LEFT ? LEFT : code == KeyEvent.KEYCODE_DPAD_RIGHT ? RIGHT : e.getUnicodeChar();
            if (c <= 0) return super.onKeyDown(code, e);
            key(c);
            return true;
        }
    }

    /** Letters that a keyboard still thinks about are typed at once, and taken back if it changes its mind. */
    private static final class Typing extends BaseInputConnection {
        private String half = "";
        Typing(Screen s) { super(s, false); }
        private void to(String now) {
            int same = 0;
            while (same < half.length() && same < now.length() && half.charAt(same) == now.charAt(same)) same++;
            if (same > 0 && Character.isHighSurrogate(now.charAt(same - 1))) same--;
            for (int n = half.codePointCount(same, half.length()); n > 0; n--) key(BACK);
            now.substring(same).codePoints().forEach(c -> key(c == '\n' ? ENTER : c));
            half = now;
        }
        private static String whole(CharSequence s) { return java.text.Normalizer.normalize(s, java.text.Normalizer.Form.NFC); }
        @Override public boolean setComposingText(CharSequence s, int at) { to(whole(s)); return true; }
        @Override public boolean commitText(CharSequence s, int at) { to(whole(s)); half = ""; return true; }
        @Override public boolean finishComposingText() { half = ""; return true; }
        @Override public boolean deleteSurroundingText(int before, int after) { half = ""; for (int i = 0; i < before; i++) key(BACK); for (int i = 0; i < after; i++) key(DEL); return true; }
        @Override public boolean deleteSurroundingTextInCodePoints(int before, int after) { return deleteSurroundingText(before, after); }
        @Override public boolean performEditorAction(int a) { key(ENTER); return true; }
        @Override public boolean sendKeyEvent(KeyEvent e) { if (e.getAction() == KeyEvent.ACTION_DOWN) ((Screen) on.screen).onKeyDown(e.getKeyCode(), e); return true; }
    }
}
