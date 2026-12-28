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
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.provider.Settings;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import android.hardware.input.InputManager;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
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
    private long mUpdateTime = 0;
    private boolean mAskedForFiles = false;   // the system's All Files Access page was opened
    private boolean mLeftForFiles = false;    // ... and this activity was paused by it
    // Some headsets keep this activity running behind the page: no pause and no resume to go by.
    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mPoll = new Runnable() {
        @Override
        public void run() {
            if (!mAskedForFiles || mDestroyed) {
                return;
            }
            if (Environment.isExternalStorageManager()) {
                mAskedForFiles = false;
                startNative();
                return;
            }
            mHandler.postDelayed(this, 500);
        }
    };
    private boolean mPermissionsAsked = false; // Android 10: the permission dialog is up

    private static native void nativeRun(Activity activity, String nativeLibDir,
                                         String filesDir, String externalDir);
    private static native void nativeRequestQuit();
    private static native void nativeMouse(float dx, float dy, float wheel, int buttons);
    private static native void nativeMousePresent(boolean present, String name);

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
        // Kept from the last start, unless the app was updated since (its files may be newer).
        if (dstFile.exists() && dstFile.length() > 0 && dstFile.lastModified() >= mUpdateTime) {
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

    private void extractStarterShaders(File userDir) {
        File shadersDir = new File(userDir, "shaders");
        if (!shadersDir.exists()) {
            shadersDir.mkdirs();
        }
        try {
            String[] shaders = getAssets().list("shaders");
            if (shaders == null) {
                return;
            }
            for (String name : shaders) {
                if (!name.endsWith(".slang") && !name.endsWith(".slangp")) {
                    continue;
                }
                File dst = new File(shadersDir, name);
                if (dst.exists() && dst.length() > 0) {
                    continue; // Preserve user-edited shaders
                }
                extractAsset("shaders/" + name, dst);
            }
        } catch (IOException e) {
            Log.w(TAG, "No bundled starter shaders: " + e.getMessage());
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getSystemService(InputManager.class).registerInputDeviceListener(mDevices, mHandler);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        try {
            mUpdateTime = getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime;
        } catch (PackageManager.NameNotFoundException e) {
            Log.w(TAG, "No package info: " + e.getMessage());
        }

        // The games, saves and settings are in the shared AzaharVR folder: the first start waits for
        // the answer, so that it does not begin in another folder.
        // The XR Elite draws a 2D page over a VR app flat on the view, with no working controls: it
        // starts without the access instead, and the player allows it in the headset's settings.
        if (noPagesInVr()) {
            startNative();
            return;
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            if (!Environment.isExternalStorageManager()) {
                try {
                    startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                            Uri.parse("package:" + getPackageName())));
                    mAskedForFiles = true;
                    mHandler.postDelayed(mPoll, 500);
                    return; // onResume, or mPoll
                } catch (Exception e) {
                    Log.w(TAG, "Could not open All Files Access settings: " + e.getMessage());
                }
            }
        } else if (checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
                != PackageManager.PERMISSION_GRANTED) {
            // Android 10: an ordinary permission (with the legacy storage model).
            requestPermissions(new String[] {Manifest.permission.READ_EXTERNAL_STORAGE,
                    Manifest.permission.WRITE_EXTERNAL_STORAGE, Manifest.permission.RECORD_AUDIO}, 1);
            mPermissionsAsked = true;
            return; // onRequestPermissionsResult
        }
        startNative();
    }

    @Override
    protected void onPause() {
        super.onPause();
        mLeftForFiles = mAskedForFiles;
        UpdateInstaller.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        // Back from the All Files Access page. Without the access, the app's own folder is used.
        if (mAskedForFiles && (mLeftForFiles || Environment.isExternalStorageManager())) {
            mAskedForFiles = false;
            startNative();
        }
        UpdateInstaller.onResume(this);
    }

    // ---- A mouse or trackball (frame_xr/input/mouse_feed.h). The pointer is captured while one is
    // connected, for its motion past the edges of a window nobody sees. ----

    private int mMouseId = -1; // the one that moved or clicked; -1 none

    private final InputManager.InputDeviceListener mDevices =
            new InputManager.InputDeviceListener() {
        @Override
        public void onInputDeviceAdded(int id) {
            captureMouse();
        }

        @Override
        public void onInputDeviceChanged(int id) {
        }

        @Override
        public void onInputDeviceRemoved(int id) {
            if (id == mMouseId) {
                mMouseId = -1;
                nativeMousePresent(false, null);
            }
        }
    };

    // A real one: the headset's own controllers can come as a virtual pointer.
    private static boolean isMouse(InputDevice device) {
        return device != null && !device.isVirtual()
                && (device.supportsSource(InputDevice.SOURCE_MOUSE)
                        || device.supportsSource(InputDevice.SOURCE_MOUSE_RELATIVE));
    }

    private void captureMouse() {
        final View view = getWindow().getDecorView();
        if (!view.hasWindowFocus()) {
            return; // onWindowFocusChanged
        }
        for (int id : InputDevice.getDeviceIds()) {
            if (isMouse(InputDevice.getDevice(id))) {
                view.setFocusableInTouchMode(true);
                view.requestFocus();
                view.setOnCapturedPointerListener((v, event) -> onMouse(event));
                view.requestPointerCapture();
                return;
            }
        }
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) {
            captureMouse();
        } else if (mMouseId != -1 && sLibsLoaded) {
            nativeMouse(0, 0, 0, 0); // nothing stays held
        }
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        return onMouse(event) || super.dispatchGenericMotionEvent(event);
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        return onMouse(event) || super.dispatchTouchEvent(event);
    }

    private boolean onMouse(MotionEvent event) {
        final boolean captured = event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE);
        if (!sLibsLoaded || (!captured && !event.isFromSource(InputDevice.SOURCE_MOUSE))
                || !isMouse(event.getDevice())) {
            return false;
        }
        if (mMouseId != event.getDeviceId()) {
            mMouseId = event.getDeviceId();
            Log.i(TAG, "Mouse: " + event.getDevice().getName() + (captured ? ", captured" : ""));
            nativeMousePresent(true, event.getDevice().getName());
        }
        final int x = captured ? MotionEvent.AXIS_X : MotionEvent.AXIS_RELATIVE_X;
        final int y = captured ? MotionEvent.AXIS_Y : MotionEvent.AXIS_RELATIVE_Y;
        float dx = event.getAxisValue(x);
        float dy = event.getAxisValue(y);
        for (int i = 0; i < event.getHistorySize(); i++) {
            dx += event.getHistoricalAxisValue(x, i);
            dy += event.getHistoricalAxisValue(y, i);
        }
        final float wheel = event.getActionMasked() == MotionEvent.ACTION_SCROLL
                ? event.getAxisValue(MotionEvent.AXIS_VSCROLL) : 0;
        nativeMouse(dx, dy, wheel, event.getButtonState() & 31);
        return true;
    }

    // The update check's Update button (citra_qt/quest_update.cpp).
    void startUpdate(String url) {
        UpdateInstaller.start(this, url);
    }

    int updateState() {
        return UpdateInstaller.state();
    }

    void cancelUpdate() {
        UpdateInstaller.cancel();
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(code, permissions, results);
        if (mPermissionsAsked) {
            mPermissionsAsked = false;
            startNative();
        }
    }

    // Set in the XR Elite's manifest (build-apk.sh).
    private boolean noPagesInVr() {
        try {
            final Bundle data = getPackageManager().getApplicationInfo(getPackageName(),
                    PackageManager.GET_META_DATA).metaData;
            return data != null && data.getBoolean("org.azaharvr.NO_PAGES_IN_VR", false);
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        }
    }

    // Whether the shared AzaharVR folder can be written to.
    private boolean hasFileAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return Environment.isExternalStorageManager();
        }
        return checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
                == PackageManager.PERMISSION_GRANTED;
    }

    private void startNative() {
        if (mStarted) {
            return;
        }
        final File filesDir = getFilesDir();
        // Downloaded texture packs: Android indexes every file of the other shared folders.
        final File packs = getExternalFilesDir(null);
        if (packs != null) {
            try {
                Os.setenv("AZAHARVR_PACK_DIR", packs.getAbsolutePath(), true);
            } catch (ErrnoException e) {
                Log.w(TAG, "No pack folder", e);
            }
        }
        extractBundledAssets(filesDir);

        File externalBase = new File(Environment.getExternalStorageDirectory(), "AzaharVR");
        // Without the access, a folder that is there already cannot be written to.
        if ((noPagesInVr() && !hasFileAccess())
                || (!externalBase.exists() && !externalBase.mkdirs())) {
            File appExt = getExternalFilesDir(null);
            externalBase = (appExt != null) ? appExt : filesDir;
            Log.w(TAG, "Falling back to app external storage: " + externalBase.getAbsolutePath());
            if (noPagesInVr()) { // nothing asked for the access: the app says so (citra_qt.cpp)
                try {
                    Os.setenv("AZAHARVR_NO_FILE_ACCESS", "1", true);
                } catch (ErrnoException e) {
                    Log.w(TAG, "No file access, and not said", e);
                }
            }
        }
        new File(externalBase, "roms").mkdirs();
        extractStarterShaders(externalBase);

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
        getSystemService(InputManager.class).unregisterInputDeviceListener(mDevices);
        mDestroyed = true;
        mHandler.removeCallbacksAndMessages(null);
        if (mNativeThread == null || !mNativeThread.isAlive()) {
            // The native side cannot start twice in a process: the next start gets a fresh one.
            Process.killProcess(Process.myPid());
        }
    }
}
