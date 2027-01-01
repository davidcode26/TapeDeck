package tapedeck;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.wifi.WifiManager;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;
import java.io.IOException;
import java.nio.ByteBuffer;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLEngine;
import javax.net.ssl.SSLEngineResult;
import javax.net.ssl.SSLEngineResult.HandshakeStatus;
import javax.net.ssl.SSLEngineResult.Status;
import javax.net.ssl.SSLParameters;

/** One https connection, over a socket of ../../tls.c's; only one thread uses it at a time. And, static, the phone's network. */
final class Net {
    static native int in(int fd, ByteBuffer b, int at, int n);
    static native int out(int fd, ByteBuffer b, int at, int n, int ms);
    static native void changed(boolean internet);
    private static final int WANT = -2, GONE = -1;
    private static final String TAG = "TapeDeck";

    private final SSLEngine tls;
    private final String host;
    private final int fd;
    private final ByteBuffer came, goes, plain;                   // as it came (written to), ready to go (read from), and what was in it (read from)
    private boolean over;                                         // nothing more comes

    Net(String host, int port, int fd) throws Exception {
        this.host = host;
        this.fd = fd;
        tls = SSLContext.getDefault().createSSLEngine(host, port);
        tls.setUseClientMode(true);
        final SSLParameters p = tls.getSSLParameters();
        p.setEndpointIdentificationAlgorithm("HTTPS");            // the certificate has to be this host's
        tls.setSSLParameters(p);
        final int most = tls.getSession().getPacketBufferSize();
        came = ByteBuffer.allocateDirect(2 * most);
        goes = ByteBuffer.allocateDirect(2 * most);
        goes.flip();
        plain = ByteBuffer.allocate(Math.max(tls.getSession().getApplicationBufferSize(), most));
        plain.flip();
        tls.beginHandshake();
    }

    /* false: the socket doesn't take it all now */
    private boolean flush(int ms) throws IOException {
        while (goes.hasRemaining()) {
            final int n = out(fd, goes, goes.position(), goes.remaining(), ms);
            if (n == WANT) return false;
            if (n < 0) throw new IOException("the connection broke off");
            goes.position(goes.position() + n);
        }
        return true;
    }
    private static final ByteBuffer NOTHING = ByteBuffer.allocate(0);
    private SSLEngineResult wrap(ByteBuffer from) throws IOException {
        goes.compact();
        try { return tls.wrap(from, goes); } finally { goes.flip(); }
    }
    /* What has come, out of its wrapping. false: a piece isn't there in full. plain is empty */
    private boolean unwrap() throws IOException {
        came.flip();
        plain.clear();
        final SSLEngineResult r;
        try { r = tls.unwrap(came, plain); } finally { came.compact(); plain.flip(); }
        if (r.getStatus() == Status.CLOSED) over = true;
        return r.getStatus() == Status.OK;
    }
    /* 1: some came, 0: the other side closed it, WANT: nothing yet */
    private int fetch() throws IOException {
        final int n = in(fd, came, came.position(), came.remaining());
        if (n == GONE) throw new IOException("the connection broke off");
        if (n <= 0) return n;
        came.position(came.position() + n);
        return 1;
    }
    /* What TLS itself has to do. 1: nothing more, 0: it waits for the other side */
    private int step() throws IOException {
        for (;;) {
            final HandshakeStatus s = tls.getHandshakeStatus();
            if (s == HandshakeStatus.NEED_TASK) { for (Runnable r; (r = tls.getDelegatedTask()) != null; ) r.run(); }
            else if (s == HandshakeStatus.NEED_WRAP) { if (!flush(0)) return 0; if (wrap(NOTHING).getStatus() == Status.CLOSED) throw new IOException("closed"); if (!flush(0)) return 0; }
            else if (s == HandshakeStatus.NEED_UNWRAP) {
                if (plain.hasRemaining()) return 1;               // what is there already is read first
                if (!unwrap()) {
                    if (over) throw new IOException("closed");
                    final int n = fetch();
                    if (n == 0) throw new IOException("closed");
                    if (n == WANT) return 0;
                }
            } else return flush(0) ? 1 : 0;
        }
    }

    /* ---- called by tls.c ---- */
    int shake() {
        try { return step(); } catch (IOException | RuntimeException e) { Log.w(TAG, "https, " + host + ": " + e.getMessage()); return GONE; }
    }
    int read(ByteBuffer to) {
        try {
            while (!plain.hasRemaining()) {
                if (over) return 0;
                if (unwrap()) { step(); continue; }               // a new key, perhaps: that is answered
                if (over) return 0;
                final int n = fetch();
                if (n <= 0) return n;
            }
            final int n = Math.min(plain.remaining(), to.remaining()), end = plain.limit();
            plain.limit(plain.position() + n);
            to.put(plain);
            plain.limit(end);
            return n;
        } catch (IOException | RuntimeException e) { Log.w(TAG, "https, " + host + ": " + e.getMessage()); return GONE; }
    }
    int write(ByteBuffer from) {
        try {
            final int all = from.remaining();
            while (from.hasRemaining()) {
                if (!flush(5000) || wrap(from).getStatus() != Status.OK) return GONE;
            }
            return flush(5000) ? all : GONE;
        } catch (IOException | RuntimeException e) { Log.w(TAG, "https, " + host + ": " + e.getMessage()); return GONE; }
    }
    /* Of what has come already: whoever waits for the socket would wait for ever for it */
    int avail() {
        try { while (!plain.hasRemaining() && !over && came.position() > 0 && unwrap()) { } } catch (IOException | RuntimeException e) { return 1; }      // read() tells
        return plain.hasRemaining() ? plain.remaining() : over ? 1 : 0;
    }

    /* ---- the phone's network ---- */
    private static Context app;
    private static WifiManager.MulticastLock hears;
    private static boolean watched;
    static void begin(Context c) {
        app = c;
        final WifiManager w = c.getSystemService(WifiManager.class);
        hears = w.createMulticastLock("TapeDeck:group");
        hears.setReferenceCounted(false);
    }
    static synchronized void watch() {
        if (watched) return;
        watched = true;
        final HandlerThread t = new HandlerThread("network");
        t.start();
        app.getSystemService(ConnectivityManager.class).registerDefaultNetworkCallback(new ConnectivityManager.NetworkCallback() {
            @Override public void onLinkPropertiesChanged(Network n, LinkProperties p) { changed(true); }        // after onAvailable, too: then it has its address
            @Override public void onLost(Network n) { changed(false); }
        }, new Handler(t.getLooper()));
    }
    private static boolean uses, rests;
    /* The Wi-Fi only passes on what is said to everybody while the deck uses it and doesn't rest: it costs battery. Power save is left
     * on: radio has a buffer, and the next song of another device is fetched whole, long before it is its turn */
    private static synchronized void hold() {
        if (uses && !rests) hears.acquire(); else hears.release();
    }
    static void uses(boolean on) { uses = on; hold(); }
    static void rests(boolean on) { rests = on; hold(); }
}
