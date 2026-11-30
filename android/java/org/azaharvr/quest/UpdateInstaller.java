package org.azaharvr.quest;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

/**
 * An update from inside the app: the release's APK, from GitHub, handed to Android's own installer,
 * which asks the player and takes only an APK signed with this app's key. Nothing starts without
 * the player choosing Update. The flow is CitraVR's (GPL); the code is this project's.
 */
final class UpdateInstaller {
    private static final String TAG = "AzaharQuest";
    private static final long MAX_BYTES = 400L * 1024 * 1024;

    // state(): 0 to 100 while it downloads, then these.
    static final int INSTALLING = 200;
    static final int NOT_DOWNLOADED = -1;
    static final int NOT_INSTALLED = -2;

    private static volatile int sState = 0;
    private static volatile boolean sCancelled = false;
    private static volatile File sReady = null; // downloaded, waiting for "install unknown apps"
    private static volatile boolean sLeft = false;

    private UpdateInstaller() {}

    static int state() {
        return sState;
    }

    static void cancel() {
        sCancelled = true;
    }

    static void start(final Activity activity, final String url) {
        sState = 0;
        sCancelled = false;
        sReady = null;
        new Thread(() -> {
            final File apk = new File(activity.getCacheDir(), "update.apk");
            if (!download(url, apk) || !isNewer(activity, apk)) {
                apk.delete();
                sState = NOT_DOWNLOADED;
                return;
            }
            activity.runOnUiThread(() -> install(activity, apk));
        }, "AzaharUpdate").start();
    }

    private static boolean allowed(URL url) {
        final String host = url.getHost();
        return "https".equals(url.getProtocol())
                && ("github.com".equals(host) || host.endsWith(".githubusercontent.com"));
    }

    private static boolean download(String address, File to) {
        HttpURLConnection c = null;
        try {
            URL url = new URL(address);
            for (int hop = 0; ; hop++) {
                if (hop > 5 || !allowed(url)) {
                    Log.w(TAG, "Update: an address that is not GitHub's");
                    return false;
                }
                c = (HttpURLConnection) url.openConnection();
                c.setInstanceFollowRedirects(false);
                c.setConnectTimeout(15000);
                c.setReadTimeout(15000);
                final int code = c.getResponseCode();
                if (code == 200) {
                    break;
                }
                final String next = code / 100 == 3 ? c.getHeaderField("Location") : null;
                c.disconnect();
                if (next == null) {
                    Log.w(TAG, "Update: status " + code);
                    return false;
                }
                url = new URL(url, next);
            }
            final long total = c.getContentLengthLong();
            if (total <= 0 || total > MAX_BYTES) {
                Log.w(TAG, "Update: size " + total);
                return false;
            }
            long done = 0;
            try (InputStream in = c.getInputStream(); OutputStream out = new FileOutputStream(to)) {
                final byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) > 0) {
                    if (sCancelled || done + n > total) {
                        return false;
                    }
                    out.write(buf, 0, n);
                    done += n;
                    sState = (int) (100 * done / total);
                }
            }
            return done == total && !sCancelled;
        } catch (Exception e) {
            Log.w(TAG, "Update: " + e.getMessage());
            return false;
        } finally {
            if (c != null) {
                c.disconnect();
            }
        }
    }

    /** This app, and a later version of it. Its signature is Android's to check. */
    private static boolean isNewer(Context context, File apk) {
        try {
            final PackageManager pm = context.getPackageManager();
            final PackageInfo next = pm.getPackageArchiveInfo(apk.getPath(), 0);
            final PackageInfo now = pm.getPackageInfo(context.getPackageName(), 0);
            return next != null && now.packageName.equals(next.packageName)
                    && next.getLongVersionCode() > now.getLongVersionCode();
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        }
    }

    private static void install(Activity activity, File apk) {
        if (sCancelled) {
            apk.delete();
            sState = NOT_DOWNLOADED;
            return;
        }
        if (!activity.getPackageManager().canRequestPackageInstalls()) {
            try {
                sReady = apk;
                sLeft = false;
                activity.startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                        Uri.parse("package:" + activity.getPackageName())));
                poll(activity, apk);
            } catch (Exception e) {
                Log.w(TAG, "Update: no page to allow installs: " + e.getMessage());
                failed(apk);
            }
            return;
        }
        sReady = null;
        sState = INSTALLING;
        new Thread(() -> commit(activity, apk), "AzaharUpdate").start();
    }

    /** Some headsets keep the activity running behind the page (no resume to go by). */
    private static void poll(final Activity activity, final File apk) {
        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            if (sReady != apk || activity.isDestroyed()) {
                return;
            }
            if (sCancelled || activity.getPackageManager().canRequestPackageInstalls()) {
                sReady = null;
                install(activity, apk);
            } else {
                poll(activity, apk);
            }
        }, 500);
    }

    private static void failed(File apk) {
        sReady = null;
        apk.delete();
        sState = NOT_INSTALLED;
    }

    /** The activity was paused (by the page where installs are allowed). */
    static void onPause() {
        sLeft = true;
    }

    /** Back from that page: goes on where installs are allowed now. */
    static void onResume(Activity activity) {
        final File apk = sReady;
        if (apk == null || !sLeft) {
            return;
        }
        if (activity.getPackageManager().canRequestPackageInstalls()) {
            install(activity, apk);
        } else {
            failed(apk);
        }
    }

    private static void commit(Context context, File apk) {
        try {
            final PackageInstaller installer = context.getPackageManager().getPackageInstaller();
            final PackageInstaller.SessionParams params = new PackageInstaller.SessionParams(
                    PackageInstaller.SessionParams.MODE_FULL_INSTALL);
            params.setAppPackageName(context.getPackageName());
            final int id = installer.createSession(params);
            try (PackageInstaller.Session session = installer.openSession(id)) {
                try (InputStream in = new FileInputStream(apk);
                        OutputStream out = session.openWrite("update.apk", 0, apk.length())) {
                    final byte[] buf = new byte[65536];
                    int n;
                    while ((n = in.read(buf)) > 0) {
                        out.write(buf, 0, n);
                    }
                    session.fsync(out);
                }
                final Intent intent = new Intent(context, Result.class);
                session.commit(PendingIntent.getBroadcast(context, id, intent,
                        PendingIntent.FLAG_UPDATE_CURRENT | mutable()).getIntentSender());
            }
            apk.delete();
        } catch (Exception e) {
            Log.w(TAG, "Update: not installed: " + e.getMessage());
            failed(apk);
        }
    }

    /** The installer adds its answer to the intent (Android 12 and newer want that said). */
    private static int mutable() {
        return android.os.Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0;
    }

    /** The installer's answer. An update that is installed ends this process before it comes. */
    public static final class Result extends BroadcastReceiver {
        @Override
        public void onReceive(Context context, Intent intent) {
            final int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS,
                    PackageInstaller.STATUS_FAILURE);
            if (status == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                final Intent confirm = intent.getParcelableExtra(Intent.EXTRA_INTENT);
                if (confirm != null) {
                    try {
                        context.startActivity(confirm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                        return;
                    } catch (Exception e) {
                        Log.w(TAG, "Update: no install page: " + e.getMessage());
                    }
                }
            } else if (status == PackageInstaller.STATUS_SUCCESS) {
                return;
            }
            Log.w(TAG, "Update: installer status " + status + " "
                    + intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
            sState = NOT_INSTALLED;
        }
    }
}
