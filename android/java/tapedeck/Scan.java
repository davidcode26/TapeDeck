package tapedeck;

import android.app.Activity;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.ImageFormat;
import android.hardware.camera2.CameraAccessException;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.media.Image;
import android.media.ImageReader;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;
import android.util.Size;
import android.view.Gravity;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.TextView;
import java.nio.ByteBuffer;
import java.util.Arrays;

/** The camera, for the QR code that another Tape Deck shows of its group. No picture is kept or sent: ../../scan.c looks for the code in each. */
public final class Scan extends Activity implements SurfaceHolder.Callback {
    static native boolean look(ByteBuffer gray, int w, int h, int stride);      // true: that was it, and it is taken care of
    private static final String TAG = "TapeDeck", CAMERA = "android.permission.CAMERA";
    private CameraDevice camera;
    private ImageReader pictures;
    private SurfaceView seen;
    private HandlerThread thread;
    private Handler at;
    private Surface to;
    private boolean opening, done;
    private Size size = new Size(1280, 720);

    static boolean can(android.content.Context c) { return c.getPackageManager().hasSystemFeature(PackageManager.FEATURE_CAMERA_ANY); }

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        final float d = getResources().getDisplayMetrics().density;
        final FrameLayout all = new FrameLayout(this);
        all.setBackgroundColor(Color.BLACK);
        seen = new SurfaceView(this);
        all.addView(seen, new FrameLayout.LayoutParams(1, 1, Gravity.CENTER));
        final TextView what = new TextView(this);
        what.setText("Point it at the QR code on your other Tape Deck: Settings, Tape Deck group");
        what.setTextColor(Color.WHITE);
        what.setTextSize(18);
        what.setGravity(Gravity.CENTER);
        what.setBackgroundColor(0x99000000);
        what.setPadding((int) (16 * d), (int) (12 * d), (int) (16 * d), (int) (12 * d));
        all.addView(what, new FrameLayout.LayoutParams(-1, -2, Gravity.BOTTOM));
        final Button no = new Button(this);
        no.setText(android.R.string.cancel);
        no.setOnClickListener(v -> finish());
        all.addView(no, new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.START));
        all.setOnApplyWindowInsetsListener((v, i) -> {
            final android.graphics.Insets e = i.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            v.setPadding(e.left, e.top, e.right, e.bottom);
            return WindowInsets.CONSUMED;
        });
        all.addOnLayoutChangeListener((v, l, t, r, bb, ol, ot, or, ob) -> { if (r - l != or - ol || bb - t != ob - ot) v.post(this::fit); });
        setContentView(all);
        getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (checkSelfPermission(CAMERA) != PackageManager.PERMISSION_GRANTED) requestPermissions(new String[] { CAMERA }, 1); else ready();
    }
    @Override public void onRequestPermissionsResult(int what, String[] asked, int[] said) {
        if (said.length == 0) { finish(); return; }
        if (said[0] == PackageManager.PERMISSION_GRANTED) { ready(); return; }
        Import.tell("The camera isn't allowed: see Tape Deck's permissions in Android's settings");
        finish();
    }
    private String id;
    private int turn;
    private void ready() {
        try {
            final CameraManager m = getSystemService(CameraManager.class);
            for (String i : m.getCameraIdList()) {
                final Integer f = m.getCameraCharacteristics(i).get(CameraCharacteristics.LENS_FACING);
                if (id == null || (f != null && f == CameraCharacteristics.LENS_FACING_BACK)) { id = i; if (f != null && f == CameraCharacteristics.LENS_FACING_BACK) break; }
            }
            if (id == null) throw new IllegalStateException("no camera");
            final CameraCharacteristics c = m.getCameraCharacteristics(id);
            final Integer o = c.get(CameraCharacteristics.SENSOR_ORIENTATION);
            turn = o != null ? o : 90;
            final StreamConfigurationMap map = c.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
            long best = Long.MAX_VALUE;
            for (Size s : map.getOutputSizes(ImageFormat.YUV_420_888)) {          // about a million points
                final long off = Math.abs((long) s.getWidth() * s.getHeight() - 1280 * 720);
                if (off < best) { best = off; size = s; }
            }
        } catch (CameraAccessException | RuntimeException e) { cannot(e); return; }
        fit();
        seen.getHolder().setFixedSize(size.getWidth(), size.getHeight());
        seen.getHolder().addCallback(this);
    }
    /* All of the camera's picture, as large as it goes */
    private void fit() {
        final View p = (View) seen.getParent();
        final int w = p.getWidth() - p.getPaddingLeft() - p.getPaddingRight(), h = p.getHeight() - p.getPaddingTop() - p.getPaddingBottom();
        final boolean up = turn % 180 != 0;
        final int a = up ? size.getHeight() : size.getWidth(), b = up ? size.getWidth() : size.getHeight();
        if (w <= 0 || h <= 0) return;
        final float k = Math.min((float) w / a, (float) h / b);
        final FrameLayout.LayoutParams l = (FrameLayout.LayoutParams) seen.getLayoutParams();
        final int nw = Math.round(a * k), nh = Math.round(b * k);
        if (l.width != nw || l.height != nh) { l.width = nw; l.height = nh; seen.setLayoutParams(l); }
    }
    private void cannot(Exception e) { Log.w(TAG, "the camera", e); Import.tell("The camera can't be used now"); finish(); }

    @Override public void surfaceCreated(SurfaceHolder h) { }
    @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int hh) { to = h.getSurface(); if (w == size.getWidth() && hh == size.getHeight()) start(); }
    @Override public void surfaceDestroyed(SurfaceHolder h) { stop(); to = null; }
    private void start() {
        if (opening || camera != null || done) return;
        opening = true;
        thread = new HandlerThread("camera");
        thread.start();
        at = new Handler(thread.getLooper());
        pictures = ImageReader.newInstance(size.getWidth(), size.getHeight(), ImageFormat.YUV_420_888, 2);
        pictures.setOnImageAvailableListener(r -> {
            try (Image i = r.acquireLatestImage()) {
                if (i == null || done) return;
                final Image.Plane p = i.getPlanes()[0];
                if (look(p.getBuffer(), i.getWidth(), i.getHeight(), p.getRowStride())) { done = true; runOnUiThread(this::finish); }
            } catch (IllegalStateException e) { Log.w(TAG, "a picture came too late"); }
        }, at);
        try {
            getSystemService(CameraManager.class).openCamera(id, new CameraDevice.StateCallback() {
                @Override public void onOpened(CameraDevice c) { runOnUiThread(() -> { opening = false; if (to == null) { c.close(); return; } camera = c; show(); }); }
                @Override public void onDisconnected(CameraDevice c) { c.close(); runOnUiThread(Scan.this::finish); }
                @Override public void onError(CameraDevice c, int e) { c.close(); runOnUiThread(() -> cannot(new IllegalStateException("error " + e))); }
            }, at);
        } catch (CameraAccessException | SecurityException | IllegalArgumentException e) { cannot(e); }
    }
    @SuppressWarnings("deprecation")
    private void show() {
        try {
            final CaptureRequest.Builder b = camera.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
            b.addTarget(to);
            b.addTarget(pictures.getSurface());
            b.set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_PICTURE);
            camera.createCaptureSession(Arrays.asList(to, pictures.getSurface()), new CameraCaptureSession.StateCallback() {
                @Override public void onConfigured(CameraCaptureSession s) {
                    try { s.setRepeatingRequest(b.build(), null, at); } catch (CameraAccessException | IllegalStateException e) { Log.w(TAG, "the camera was closed meanwhile"); }
                }
                @Override public void onConfigureFailed(CameraCaptureSession s) { runOnUiThread(() -> cannot(new IllegalStateException("not configured"))); }
            }, at);
        } catch (CameraAccessException | RuntimeException e) { cannot(e); }
    }
    private void stop() {
        if (camera != null) { camera.close(); camera = null; }
        if (thread != null) {
            final ImageReader r = pictures;
            at.post(r::close);                                    // after the picture it is looking at
            thread.quitSafely();
            thread = null;
            pictures = null;
        }
    }
}
