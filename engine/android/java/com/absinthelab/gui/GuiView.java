package com.absinthelab.gui;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Paint;
import android.os.Build;
import android.view.DisplayCutout;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.WindowInsets;
import android.widget.ScrollView;

/** The window: the system's scroller around the page, so scrolling feels like any other app's. */
final class GuiView extends ScrollView {
    final GuiPage page;

    private final Paint strip = new Paint();
    private int top;     // the status bar's height
    private int buttons; // the navigation bar's, when it has buttons and not just the gesture line
    private int goTo = -1;
    private boolean goSmooth;
    private boolean measuring;
    private boolean byHand; // a finger moved the page last, not the wheel or the engine

    GuiView(GuiActivity activity) {
        super(activity);
        page = new GuiPage(activity, this);
        addView(page, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        setBackgroundColor(Gui.background);
        if (Build.VERSION.SDK_INT >= 26) {
            setDefaultFocusHighlightEnabled(false);
        }
    }

    boolean canScroll() {
        return canScrollVertically(1) || canScrollVertically(-1);
    }

    /** Scrolls once the page has the height C just gave it. */
    void go(int y, boolean smooth) {
        goTo = y;
        goSmooth = smooth;
        byHand = false;
        if (!measuring) {
            requestLayout();
        }
    }

    @Override
    protected void onMeasure(int widthSpec, int heightSpec) {
        measuring = true;
        Gui.resize(MeasureSpec.getSize(widthSpec), MeasureSpec.getSize(heightSpec));
        super.onMeasure(widthSpec, heightSpec);
        measuring = false;
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
        super.onLayout(changed, l, t, r, b);
        if (goTo >= 0) {
            int y = goTo;
            goTo = -1;
            smoothScrollBy(0, 0); // ends a fling
            if (goSmooth) {
                smoothScrollTo(0, y);
            } else {
                scrollTo(0, y);
            }
        }
    }

    @Override
    protected void onScrollChanged(int l, int t, int oldl, int oldt) {
        super.onScrollChanged(l, t, oldl, oldt);
        Gui.scrolled(t, byHand);
        page.scrolled(t, getHeight());
    }

    // A mouse selects and drags; only fingers and the wheel scroll.
    @Override
    public boolean onInterceptTouchEvent(MotionEvent e) {
        if (Gui.locked || e.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE) {
            return false;
        }
        if (e.getActionMasked() == MotionEvent.ACTION_DOWN) {
            byHand = true;
        }
        return super.onInterceptTouchEvent(e);
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent e) {
        if (e.isFromSource(InputDevice.SOURCE_CLASS_POINTER) && e.getActionMasked() == MotionEvent.ACTION_SCROLL) {
            byHand = false; // GuiPage already told Go about the wheel
        }
        return super.onGenericMotionEvent(e);
    }

    // What scrolls past the ends goes under the system's bars, not behind their text and buttons.
    @Override
    protected void dispatchDraw(Canvas canvas) {
        super.dispatchDraw(canvas);
        int y = getScrollY();
        int end = y + getHeight();
        strip.setColor(Gui.background | 0xFF000000);
        if (y > 0) {
            canvas.drawRect(0, y, getWidth(), y + top, strip);
        }
        if (end < page.getHeight()) {
            canvas.drawRect(0, end - buttons, getWidth(), end, strip);
        }
    }

    @SuppressWarnings("deprecation")
    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets in) {
        int left, right, bottom, keyboard;
        if (Build.VERSION.SDK_INT >= 30) {
            Insets bars = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            left = bars.left;
            top = bars.top;
            right = bars.right;
            bottom = bars.bottom;
            buttons = in.getInsets(WindowInsets.Type.tappableElement()).bottom;
            keyboard = in.getInsets(WindowInsets.Type.ime()).bottom;
        } else {
            left = in.getSystemWindowInsetLeft();
            top = in.getSystemWindowInsetTop();
            right = in.getSystemWindowInsetRight();
            // The stable insets, the bars without the keyboard, only come to the window itself.
            WindowInsets root = getRootWindowInsets();
            int low = in.getSystemWindowInsetBottom();
            bottom = Math.min(low, (root != null ? root : in).getStableInsetBottom());
            keyboard = low > bottom ? low : 0;
            buttons = Build.VERSION.SDK_INT == 29 ? in.getTappableElementInsets().bottom : bottom;
            DisplayCutout cut = Build.VERSION.SDK_INT >= 28 ? in.getDisplayCutout() : null;
            if (cut != null) {
                left = Math.max(left, cut.getSafeInsetLeft());
                top = Math.max(top, cut.getSafeInsetTop());
                right = Math.max(right, cut.getSafeInsetRight());
                bottom = Math.max(bottom, cut.getSafeInsetBottom());
            }
        }
        Gui.insets(left, top, right, bottom, keyboard);
        invalidate();
        return in;
    }

    @Override
    public void setBackgroundColor(int color) {
        super.setBackgroundColor(color | Color.BLACK);
    }
}
