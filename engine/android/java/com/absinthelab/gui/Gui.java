package com.absinthelab.gui;

import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.os.Handler;
import android.os.Looper;

/**
 * Where C and Java meet: the native methods of engine/android_daemon.c and what it calls back.
 * Everything runs on the UI thread. Sizes are device pixels.
 */
final class Gui {
    static final int DOWN = 0, UP = 1, MOVE = 2, HOVER = 3, LEAVE = 4, PRESS = 5, RELEASE = 6, CANCEL = 7;
    static final int SHIFT = 1, REMOTE = 2, REPEAT = 4;

    static final Handler main = new Handler(Looper.getMainLooper());

    static Context app;
    // They come and go with the system's whims; the engine and its page outlive them.
    static GuiActivity activity;
    static GuiView view;

    static boolean started;
    static boolean ready;   // the page exists
    static String title = "";
    static boolean locked;  // the pointer is locked: movement is all that counts
    static boolean canBack;
    static boolean fullscreen;
    static boolean animating;
    static int background = 0xFFFFFFFF;
    static long frameNanos; // the shortest time between animation frames, 0 = the display's rate
    static int[] ops = new int[1024];
    static Bitmap[] frames = new Bitmap[4];

    // Java to C

    static native void start(String apk, String files, String cache, String zone, int terminal);
    static native void font(float scale);
    static native void resize(int width, int height);
    static native void insets(int left, int top, int right, int bottom, int keyboard);
    static native int flush();
    static native int paint(int top, int bottom);
    static native void scrolled(int y, boolean byHand);
    static native void active(boolean on);
    static native void visible(boolean on);
    static native void closed();
    static native void back();
    static native void blink();
    static native void pointer(int kind, float x, float y, int button);
    static native void motion(float dx, float dy);
    static native void wheel(float x, float y);
    static native boolean inputAt(float x, float y);
    static native int cursor(float x, float y);
    static native boolean key(int code, int unicode, int flags, boolean down);
    static native void edited(String text, int caret);
    static native void done();
    static native void blurred();
    static native void unlock();
    static native void padButton(int device, int code, boolean down);
    static native void padAxes(int device, float[] axes);
    static native void padGone(int device);
    static native void webEvent(long id, int kind, String data);
    static native boolean webAllowed(String[] allow, String url); // any thread

    // C to Java

    static void ready(String name, boolean full, int fps) {
        ready = true;
        title = name;
        frameNanos = fps > 0 ? 1000000000L / fps : 0;
        fullscreen = full;
        if (activity != null) {
            activity.setTitle(title);
            activity.applyBars();
        }
        layout();
        redraw();
    }

    static void layout() {
        if (view != null) {
            view.page.requestLayout();
        }
    }

    static void redraw() {
        if (view != null) {
            view.page.invalidate();
        }
    }

    static void scrollTo(int y, boolean smooth) {
        if (view != null) {
            view.go(y, smooth);
        }
    }

    static void background(int color) {
        background = color;
        if (view != null) {
            view.setBackgroundColor(color);
            activity.applyBars();
        }
    }

    private static final Runnable blinker = new Runnable() {
        @Override
        public void run() {
            blink();
            main.postDelayed(this, 500);
        }
    };

    static void blinking(boolean on) {
        main.removeCallbacks(blinker);
        if (on) {
            main.postDelayed(blinker, 500);
        }
    }

    static void animate(boolean on) {
        animating = on;
        redraw();
    }

    static void keyboard(boolean show) {
        if (view != null) {
            view.page.showKeyboard(show);
        }
    }

    static void input(String text, int caret, boolean next) {
        if (GuiPage.setInput(text, caret, next) && view != null) {
            view.page.restartKeyboard();
        }
    }

    static void lock(boolean on) {
        locked = on;
        if (view != null) {
            view.page.capture(on);
        }
    }

    static void backable(boolean on) {
        canBack = on;
        if (activity != null) {
            activity.applyBack();
        }
    }

    /** The commands are GUI_WINDOW_* of types/app.h. */
    static void window(int command) {
        if (activity == null) {
            if (command == 0) {
                close();
            }
            return;
        }
        switch (command) {
        case 0:
            activity.finishAndRemoveTask();
            break;
        case 1:
            activity.moveTaskToBack(true);
            break;
        case 3:
        case 4:
            fullscreen = command == 3;
            activity.applyBars();
            break;
        default:
            break;
        }
    }

    /** The window is gone for good: Start returns. */
    static void close() {
        ready = false;
        backable(false);
        closed();
    }

    /** The program ended. The app may have been opened again while it did: then it starts over. */
    static void over() {
        if (activity != null) {
            app.startActivity(Intent.makeRestartActivityTask(activity.getComponentName()));
        }
    }

    static Bitmap frame(int id, int width, int height) {
        if (id >= frames.length) {
            frames = java.util.Arrays.copyOf(frames, id * 2);
        }
        frames[id] = width > 0 ? Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888) : null;
        return frames[id];
    }
}
