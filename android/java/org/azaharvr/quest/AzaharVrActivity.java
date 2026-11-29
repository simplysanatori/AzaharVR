package org.azaharvr.quest;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.AssetManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Process;
import android.provider.Settings;
import android.util.Log;
import android.view.WindowManager;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;

public class AzaharVrActivity extends Activity {
    private static final String TAG = "AzaharQuest";
    private static boolean sLibsLoaded = false;

    private Thread mNativeThread;
    private volatile boolean mStarted = false;
    private volatile boolean mDestroyed = false;

    private static native void nativeRun(Activity activity, String nativeLibDir,
                                         String filesDir, String externalDir);
    private static native void nativeRequestQuit();

    private static synchronized void loadNativeLibraries() {
        if (sLibsLoaded) {
            return;
        }
        String[] libs = {
            "c++_shared",
            "Qt6Core_arm64-v8a",
            "Qt6Gui_arm64-v8a",
            "Qt6Widgets_arm64-v8a",
            "Qt6Network_arm64-v8a",
            "Qt6Svg_arm64-v8a",
            "Qt6Concurrent_arm64-v8a",
            "Qt6Multimedia_arm64-v8a",
            "openxr_loader",
            "azahar_quest"
        };
        for (String lib : libs) {
            try {
                System.loadLibrary(lib);
                Log.i(TAG, "Loaded lib" + lib + ".so");
            } catch (UnsatisfiedLinkError e) {
                Log.e(TAG, "Failed to load lib" + lib + ".so: " + e.getMessage());
                throw e;
            }
        }
        sLibsLoaded = true;
    }

    private void extractAsset(String assetPath, File dstFile) {
        if (dstFile.exists() && dstFile.length() > 0) {
            return;
        }
        File parent = dstFile.getParentFile();
        if (parent != null && !parent.exists()) {
            parent.mkdirs();
        }
        AssetManager am = getAssets();
        try (InputStream in = am.open(assetPath);
             FileOutputStream out = new FileOutputStream(dstFile)) {
            byte[] buf = new byte[16384];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
            Log.i(TAG, "Extracted asset " + assetPath + " -> " + dstFile.getAbsolutePath());
        } catch (IOException e) {
            Log.w(TAG, "Optional asset missing (" + assetPath + "): " + e.getMessage());
        }
    }

    private void extractBundledAssets(File filesDir) {
        extractAsset("fonts/NotoSans-Regular.ttf", new File(filesDir, "fonts/NotoSans-Regular.ttf"));
        extractAsset("fonts/NotoSans-Bold.ttf", new File(filesDir, "fonts/NotoSans-Bold.ttf"));
        extractAsset("art/NotoSans-Regular.ttf", new File(filesDir, "art/NotoSans-Regular.ttf"));
        extractAsset("art/NotoSans-Bold.ttf", new File(filesDir, "art/NotoSans-Bold.ttf"));
        extractAsset("art/logo.png", new File(filesDir, "art/logo.png"));
        extractAsset("certs/cacert.pem", new File(filesDir, "certs/cacert.pem"));
        try {
            String[] models = getAssets().list("art/controller-models");
            if (models != null) {
                for (String name : models) {
                    if (name.endsWith(".model")) {
                        extractAsset("art/controller-models/" + name,
                                new File(filesDir, "art/controller-models/" + name));
                    }
                }
            }
        } catch (IOException e) {
            Log.w(TAG, "No bundled controller models: " + e.getMessage());
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        // Request All Files Access if not already granted (ADB install script grants this via appops).
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && !Environment.isExternalStorageManager()) {
            try {
                Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName()));
                startActivity(intent);
            } catch (Exception e) {
                Log.w(TAG, "Could not open All Files Access settings: " + e.getMessage());
            }
        }

        // Android 10: the shared folder is an ordinary permission (with the legacy storage model).
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R
                && checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
                        != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[] {Manifest.permission.READ_EXTERNAL_STORAGE,
                    Manifest.permission.WRITE_EXTERNAL_STORAGE, Manifest.permission.RECORD_AUDIO}, 1);
        }

        final File filesDir = getFilesDir();
        extractBundledAssets(filesDir);

        File externalBase = new File(Environment.getExternalStorageDirectory(), "AzaharVR");
        if (!externalBase.exists() && !externalBase.mkdirs()) {
            File appExt = getExternalFilesDir(null);
            externalBase = (appExt != null) ? appExt : filesDir;
            Log.w(TAG, "Falling back to app external storage: " + externalBase.getAbsolutePath());
        } else {
            new File(externalBase, "roms").mkdirs();
        }

        loadNativeLibraries();

        final String nativeLibDir = getApplicationInfo().nativeLibraryDir;
        final String filesPath = filesDir.getAbsolutePath();
        final String externalPath = externalBase.getAbsolutePath();

        if (!mStarted) {
            mStarted = true;
            mNativeThread = new Thread(() -> {
                Log.i(TAG, "Starting Azahar VR native thread (external=" + externalPath + ")");
                try {
                    nativeRun(AzaharVrActivity.this, nativeLibDir, filesPath, externalPath);
                } catch (Throwable t) {
                    Log.e(TAG, "Uncaught exception in native thread", t);
                }
                Log.i(TAG, "Azahar VR native thread exited");
                if (mDestroyed) { // the shutdown took longer than onDestroy waits
                    Process.killProcess(Process.myPid());
                }
                runOnUiThread(() -> {
                    if (!isFinishing()) {
                        finish();
                    }
                });
            }, "AzaharQtMain");
            mNativeThread.start();
        }
    }

    @Override
    protected void onDestroy() {
        Log.i(TAG, "onDestroy: requesting native shutdown");
        if (mStarted) {
            nativeRequestQuit();
            if (mNativeThread != null) {
                try {
                    mNativeThread.join(5000);
                } catch (InterruptedException ignored) {
                }
            }
        }
        super.onDestroy();
        mDestroyed = true;
        if (mNativeThread == null || !mNativeThread.isAlive()) {
            // The native side cannot start twice in a process: the next start gets a fresh one.
            Process.killProcess(Process.myPid());
        }
    }
}
