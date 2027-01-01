package tapedeck;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.app.job.JobInfo;
import android.app.job.JobParameters;
import android.app.job.JobScheduler;
import android.app.job.JobService;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.util.Log;
import java.nio.charset.StandardCharsets;

/**
 * Listening to the songs (../../hearing.c) goes on when the app has left the screen, while the phone is plugged in. Android would stop the app there, but for
 * a service that says what it does, for six hours a day, counted anew when the app is opened. What is left then, or when the phone is plugged in later, is for a job,
 * which Android runs while it charges, a while at a time. Neither opens the app: once Android has ended it, the rest waits until somebody does.
 * All of it on the main thread.
 */
public final class Hear extends Service {
    private static final String TAG = "TapeDeck";
    private static final int NOTE = 3, JOB = 1;                   // the notes 1 and 2 are Player's and Import's
    private static final int LOOK = 10000, DONE = 6;              // ms; so many looks without anything left: the listener looks for more in between
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static Context app;
    private static Hear on;
    private static JobParameters job;
    private static Job jobs;
    private static PowerManager.WakeLock awake;
    private static boolean seen = true;
    private static int none;
    private static String said = "";

    static native int left();                                     // hearing.c. 0: nothing to do, 1: there is, but not now (on battery), 2: it goes on, 3: not known yet
    static native byte[] says();
    static native void keeps(boolean on);                         // screen.c: the deck doesn't rest

    static void begin(Context c) {
        app = c;
        awake = c.getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "TapeDeck:hears");
        awake.setReferenceCounted(false);
        final NotificationChannel ch = new NotificationChannel("hear", "Listening to songs", NotificationManager.IMPORTANCE_LOW);
        ch.setShowBadge(false);
        c.getSystemService(NotificationManager.class).createNotificationChannel(ch);
        seen(seen);
    }
    /* The app is on the screen, or leaves it: then this is the last moment at which Android lets a service begin */
    static void seen(boolean yes) {
        seen = yes;
        if (app == null) return;
        if (yes) { stop(false); app.getSystemService(JobScheduler.class).cancel(JOB); return; }
        final int l = left();
        if (l == 0) return;
        if (l >= 2) try { app.startForegroundService(new Intent(app, Hear.class)); return; } catch (RuntimeException e) { Log.w(TAG, "the listening can't go on by itself", e); }
        later();
    }
    private static void later() {
        final int r = app.getSystemService(JobScheduler.class).schedule(new JobInfo.Builder(JOB, new ComponentName(app, Job.class)).setRequiresCharging(true).setMinimumLatency(1000).build());
        Log.i(TAG, "the listening goes on as a job when the phone charges" + (r == JobScheduler.RESULT_SUCCESS ? "" : ": refused"));
    }
    private static final Runnable look = Hear::look;
    private static void look() {
        main.removeCallbacks(look);
        if (on == null && job == null) return;
        final int l = left();
        none = l == 0 || l == 3 ? none + 1 : 0;
        if (l == 1 || none >= DONE) { stop(l == 1); return; }
        if (on != null) {
            final String s = new String(says(), StandardCharsets.UTF_8);
            if (!s.equals(said)) { said = s; app.getSystemService(NotificationManager.class).notify(NOTE, note()); }
        }
        main.postDelayed(look, LOOK);
    }
    private static void go(String as) {
        Log.i(TAG, "the listening goes on as a " + as);
        none = 0;
        awake.acquire();
        keeps(true);
        main.removeCallbacks(look);
        main.postDelayed(look, LOOK);
    }
    /* more: the rest is for a job */
    private static void stop(boolean more) {
        main.removeCallbacks(look);
        final boolean was = on != null || job != null;
        if (on != null) { final Hear h = on; on = null; h.stopForeground(STOP_FOREGROUND_REMOVE); h.stopSelf(); }
        if (job != null) { final JobParameters p = job; job = null; jobs.jobFinished(p, false); }
        if (!was) return;
        Log.i(TAG, more ? "the listening stops for now" : seen ? "the listening goes on in the app" : "the listening is done");
        keeps(false);
        awake.release();
        if (more) later();
    }
    private static Notification note() {
        return new Notification.Builder(app, "hear").setSmallIcon(app.getResources().getIdentifier("tape", "drawable", "local.tapedeck.android"))
            .setContentTitle("Listening to how your songs sound").setContentText(said).setOngoing(true).setShowWhen(false)
            .setContentIntent(PendingIntent.getActivity(app, 0, new Intent(app, Deck.class), PendingIntent.FLAG_IMMUTABLE)).build();
    }

    /* ---- the service ---- */
    @Override public IBinder onBind(Intent i) { return null; }
    @Override public int onStartCommand(Intent i, int flags, int start) {
        if (app == null) { stopSelf(); return START_NOT_STICKY; }
        said = new String(says(), StandardCharsets.UTF_8);
        startForeground(NOTE, note(), ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);       // it has to, once it was asked for
        if (seen) { stopForeground(STOP_FOREGROUND_REMOVE); stopSelf(); return START_NOT_STICKY; }
        if (on == null) { on = this; go("service"); }
        return START_NOT_STICKY;
    }
    @Override public void onTimeout(int start, int type) { Log.i(TAG, "the six hours are over"); stop(true); }
    @Override public void onDestroy() { if (on == this) stop(!seen); }

    /* ---- the job ---- */
    public static final class Job extends JobService {
        @Override public boolean onStartJob(JobParameters p) {
            final int l = app == null || seen || on != null ? 0 : left();
            if (l == 0) { Log.i(TAG, "nothing for the job to do"); return false; }
            if (l == 1) { Log.i(TAG, "the job comes before the power does"); main.post(() -> jobFinished(p, true)); return true; }      // again, in half a minute or later
            job = p;
            jobs = this;
            go("job");
            return true;
        }
        /* its time is over, or the phone was unplugged: again, later */
        @Override public boolean onStopJob(JobParameters p) {
            if (job == null) return false;
            job = null;                                           // finished already
            stopped();
            return true;
        }
    }
    private static void stopped() { main.removeCallbacks(look); Log.i(TAG, "the job has to stop for now"); keeps(false); awake.release(); }
}
