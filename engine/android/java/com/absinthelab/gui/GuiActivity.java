package com.absinthelab.gui;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Color;
import android.hardware.input.InputManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.View;
import android.view.ViewTreeObserver;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;
import java.util.TimeZone;

/** The app's only activity: loads the Go program and shows its page. */
public final class GuiActivity extends Activity implements InputManager.InputDeviceListener {
    private static final int PICK_FILES = 1;
    private static final long SPLASH_LIMIT_MS = 3000;

    private Object backCallback; // OnBackInvokedCallback, from Android 13 on
    private boolean backOn;
    private ValueCallback<Uri[]> picking;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(null);
        Window window = getWindow();
        window.addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
        window.setStatusBarColor(Color.TRANSPARENT);
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams p = window.getAttributes();
            p.layoutInDisplayCutoutMode = Build.VERSION.SDK_INT >= 30
                ? WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                : WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            window.setAttributes(p);
        }

        Gui.app = getApplicationContext();
        Gui.activity = this;
        final GuiView view = new GuiView(this);
        Gui.view = view;
        setContentView(view);
        if (Build.VERSION.SDK_INT >= 29) { // only now: setContentView takes the theme's
            window.setNavigationBarContrastEnforced(false);
            window.setStatusBarContrastEnforced(false);
        }
        GuiWeb.adopt(this, view.page);
        applyBars();
        applyBack();

        if (!Gui.started) {
            Gui.started = true;
            Bundle about = about();
            System.loadLibrary(about.getString("gui.library", "app"));
            applyFont();
            Gui.start(getPackageCodePath(), getFilesDir().getPath(), getCacheDir().getPath(),
                TimeZone.getDefault().getID(), about.getInt("gui.terminal"));
        } else {
            applyFont();
            setTitle(Gui.title);
        }
        ((InputManager) getSystemService(Context.INPUT_SERVICE)).registerInputDeviceListener(this, null);
        for (int id : InputDevice.getDeviceIds()) {
            onInputDeviceAdded(id);
        }

        // Keeps the splash screen until the page exists, so nothing blank flashes by.
        final long start = SystemClock.uptimeMillis();
        view.getViewTreeObserver().addOnPreDrawListener(new ViewTreeObserver.OnPreDrawListener() {
            @Override
            public boolean onPreDraw() {
                if (!Gui.ready && SystemClock.uptimeMillis() - start < SPLASH_LIMIT_MS) {
                    return false;
                }
                view.getViewTreeObserver().removeOnPreDrawListener(this);
                return true;
            }
        });
    }

    /** What the manifest says about the program: its library, and where "gui run" listens. */
    private Bundle about() {
        try {
            ActivityInfo info = getPackageManager().getActivityInfo(getComponentName(), PackageManager.GET_META_DATA);
            return info.metaData != null ? info.metaData : new Bundle();
        } catch (PackageManager.NameNotFoundException e) {
            return new Bundle();
        }
    }

    private void applyFont() {
        if (GuiText.load(this)) {
            Gui.font(getResources().getDisplayMetrics().density);
        }
    }

    // Rotation, split screen, dark mode, a new text size: the page stays, laid out again.
    @Override
    public void onConfigurationChanged(Configuration config) {
        super.onConfigurationChanged(config);
        applyFont();
        applyBars();
    }

    @Override
    protected void onStart() {
        super.onStart();
        Gui.visible(true);
        GuiWeb.pauseAll(false);
    }

    @Override
    protected void onStop() {
        super.onStop();
        GuiWeb.pauseAll(true);
        Gui.visible(false);
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        Gui.active(focused);
        if (focused) {
            applyBars(); // the system brings the bars back while another window has focus
        }
    }

    @Override
    protected void onDestroy() {
        ((InputManager) getSystemService(Context.INPUT_SERVICE)).unregisterInputDeviceListener(this);
        super.onDestroy();
        if (Gui.activity == this) {
            Gui.activity = null;
            Gui.view = null;
            if (isFinishing()) {
                Gui.close();
            }
        }
    }

    // Back goes to the previous page; with none, the system leaves the app.

    @SuppressWarnings("deprecation")
    @Override
    public void onBackPressed() {
        if (Gui.canBack) {
            Gui.back();
        } else {
            super.onBackPressed();
        }
    }

    void applyBack() {
        if (Build.VERSION.SDK_INT >= 33 && backOn != Gui.canBack) {
            backOn = Gui.canBack;
            backCallback = Back.set(this, backCallback, backOn);
        }
    }

    // Apart, so older systems never look for these classes.
    private static final class Back {
        static Object set(Activity a, Object callback, boolean on) {
            OnBackInvokedDispatcher d = a.getOnBackInvokedDispatcher();
            OnBackInvokedCallback c = callback != null ? (OnBackInvokedCallback) callback
                : new OnBackInvokedCallback() {
                    @Override
                    public void onBackInvoked() {
                        Gui.back();
                    }
                };
            if (on) {
                d.registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, c);
            } else {
                d.unregisterOnBackInvokedCallback(c);
            }
            return c;
        }
    }

    // The page draws behind the bars; their icons contrast with the app's background.
    @SuppressWarnings("deprecation")
    void applyBars() {
        int c = Gui.background;
        boolean light = 0.2126 * Color.red(c) + 0.7152 * Color.green(c) + 0.0722 * Color.blue(c) >= 128;
        Window window = getWindow();
        // Before Android 8 the navigation icons are always white, so they need a shade on light pages.
        window.setNavigationBarColor(Build.VERSION.SDK_INT < 26 && light ? 0x66000000 : Color.TRANSPARENT);
        if (Build.VERSION.SDK_INT >= 30) {
            window.setDecorFitsSystemWindows(false);
            WindowInsetsController bars = window.getInsetsController();
            if (bars == null) {
                return;
            }
            int mask = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
            bars.setSystemBarsAppearance(light ? mask : 0, mask);
            if (Gui.fullscreen) {
                bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                bars.hide(WindowInsets.Type.systemBars());
            } else {
                bars.show(WindowInsets.Type.systemBars());
            }
            return;
        }
        int flags = View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION;
        if (light) {
            flags |= View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
            if (Build.VERSION.SDK_INT >= 26) {
                flags |= View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
            }
        }
        if (Gui.fullscreen) {
            flags |= View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY;
        } else {
            flags |= View.SYSTEM_UI_FLAG_LAYOUT_STABLE; // it keeps the room of bars that are hidden
        }
        window.getDecorView().setSystemUiVisibility(flags);
    }

    @SuppressWarnings("deprecation")
    @Override
    public void setTitle(CharSequence title) {
        super.setTitle(title);
        setTaskDescription(new ActivityManager.TaskDescription(title.toString()));
    }

    // Files for a web page's <input type=file>.

    boolean pickFiles(ValueCallback<Uri[]> callback, WebChromeClient.FileChooserParams params) {
        if (picking != null) {
            picking.onReceiveValue(null);
        }
        picking = callback;
        try {
            startActivityForResult(params.createIntent(), PICK_FILES);
            return true;
        } catch (RuntimeException e) { // nothing on the device picks files
            picking = null;
            return false;
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        if (request == PICK_FILES && picking != null) {
            ValueCallback<Uri[]> callback = picking;
            picking = null;
            callback.onReceiveValue(WebChromeClient.FileChooserParams.parseResult(result, data));
        }
    }

    // Game controllers

    static boolean isPad(InputDevice d) {
        return d != null && !d.isVirtual()
            && ((d.getSources() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                || (d.getSources() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK);
    }

    @Override
    public void onInputDeviceAdded(int id) {
        if (isPad(InputDevice.getDevice(id))) {
            Gui.padAxes(id, new float[8]);
        }
    }

    @Override
    public void onInputDeviceChanged(int id) {
    }

    @Override
    public void onInputDeviceRemoved(int id) {
        Gui.padGone(id);
    }
}
