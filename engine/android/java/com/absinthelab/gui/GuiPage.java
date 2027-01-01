package com.absinthelab.gui;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapShader;
import android.graphics.Canvas;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.os.Build;
import android.text.InputType;
import android.text.Selection;
import android.text.SpannableStringBuilder;
import android.text.method.TextKeyListener;
import android.view.ActionMode;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.Menu;
import android.view.MenuItem;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

/** The page: replays what C drew, holds the browsers and turns touches and keys into C's events. */
final class GuiPage extends ViewGroup {
    // What to draw, as engine/android/ui.c writes it.
    private static final int BOX = 0, ROUND = 1, SHAPE = 2, BORDER = 3, BORDER_SHAPE = 4, TEXT = 5, CLIP = 6,
        CLIP_SHAPE = 7, RESTORE = 8, FRAME = 9, IMAGE = 10;
    private static final int PRESSED_MS = 64; // how long a quick tap shows its hover style

    /** Where a browser sits in the page. */
    static final class Place extends LayoutParams {
        int x, y;

        Place() {
            super(0, 0);
        }
    }

    private final GuiView scroller;
    private final InputMethodManager keyboards;

    GuiPage(GuiActivity activity, GuiView scroller) {
        super(activity);
        this.scroller = scroller;
        keyboards = (InputMethodManager) activity.getSystemService(Context.INPUT_METHOD_SERVICE);
        setWillNotDraw(false);
        setFocusable(true);
        setFocusableInTouchMode(true);
        if (Build.VERSION.SDK_INT >= 26) {
            setDefaultFocusHighlightEnabled(false);
        }
        if (Build.VERSION.SDK_INT >= 25) {
            setRevealOnFocusHint(false);
        }
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        requestFocus();
    }

    // Layout

    @Override
    protected void onMeasure(int widthSpec, int heightSpec) {
        int height = Gui.flush();
        for (int i = 0; i < getChildCount(); i++) {
            LayoutParams p = getChildAt(i).getLayoutParams();
            getChildAt(i).measure(MeasureSpec.makeMeasureSpec(p.width, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(p.height, MeasureSpec.EXACTLY));
        }
        setMeasuredDimension(MeasureSpec.getSize(widthSpec), height);
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
        for (int i = 0; i < getChildCount(); i++) {
            View c = getChildAt(i);
            Place p = (Place) c.getLayoutParams();
            c.layout(p.x, p.y, p.x + p.width, p.y + p.height);
        }
    }

    // Drawing. The system keeps what onDraw recorded and moves it while the page scrolls, so it is
    // only recorded again when something changes or the scroll leaves the part that was.

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint image = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Matrix matrix = new Matrix();
    private final Path path = new Path();
    private final RectF box = new RectF();
    private final float[] radii = new float[8];
    private int recordedTop, recordedBottom;
    private long frameDue;

    void scrolled(int y, int height) {
        if (y < recordedTop || y + height > recordedBottom) {
            invalidate();
        }
    }

    private final Runnable nextFrame = new Runnable() {
        @Override
        public void run() {
            invalidate();
        }
    };

    @Override
    protected void onDraw(Canvas c) {
        int margin = Gui.animating ? 0 : scroller.getHeight() / 2;
        recordedTop = Math.max(scroller.getScrollY() - margin, 0);
        recordedBottom = scroller.getScrollY() + scroller.getHeight() + margin;
        if (recordedTop == 0) {
            recordedTop = Integer.MIN_VALUE;
        }
        stroke.setStyle(Paint.Style.STROKE);
        replay(c, Gui.ops, Gui.paint(Math.max(recordedTop, 0), recordedBottom));
        if (recordedBottom >= getHeight()) {
            recordedBottom = Integer.MAX_VALUE;
        }
        if (Gui.animating) {
            askNextFrame();
        }
    }

    private void askNextFrame() {
        long now = System.nanoTime();
        frameDue = Math.max(frameDue + Gui.frameNanos, now);
        long wait = (frameDue - now) / 1000000 - 8; // half a frame early, to be drawn on time
        removeCallbacks(nextFrame);
        if (Gui.frameNanos > 0 && wait > 0) {
            postDelayed(nextFrame, wait);
        } else {
            postInvalidateOnAnimation();
        }
    }

    private static float f(int bits) {
        return Float.intBitsToFloat(bits);
    }

    private Path shape(int[] o, int i) {
        box.set(f(o[i]), f(o[i + 1]), f(o[i + 2]), f(o[i + 3]));
        for (int j = 0; j < 4; j++) {
            radii[j * 2] = radii[j * 2 + 1] = f(o[i + 4 + j]);
        }
        path.rewind();
        path.addRoundRect(box, radii, Path.Direction.CW);
        return path;
    }

    private void replay(Canvas c, int[] o, int len) {
        o = Gui.ops; // paint may have grown it
        for (int i = 0; i < len;) {
            switch (o[i]) {
            case BOX:
                fill.setColor(o[i + 1]);
                c.drawRect(f(o[i + 2]), f(o[i + 3]), f(o[i + 4]), f(o[i + 5]), fill);
                i += 6;
                break;
            case ROUND:
                fill.setColor(o[i + 1]);
                c.drawRoundRect(f(o[i + 2]), f(o[i + 3]), f(o[i + 4]), f(o[i + 5]), f(o[i + 6]), f(o[i + 6]), fill);
                i += 7;
                break;
            case SHAPE:
                fill.setColor(o[i + 1]);
                c.drawPath(shape(o, i + 2), fill);
                i += 10;
                break;
            case BORDER:
                stroke.setColor(o[i + 1]);
                stroke.setStrokeWidth(f(o[i + 2]));
                c.drawRoundRect(f(o[i + 3]), f(o[i + 4]), f(o[i + 5]), f(o[i + 6]), f(o[i + 7]), f(o[i + 7]), stroke);
                i += 8;
                break;
            case BORDER_SHAPE:
                stroke.setColor(o[i + 1]);
                stroke.setStrokeWidth(f(o[i + 2]));
                c.drawPath(shape(o, i + 3), stroke);
                i += 11;
                break;
            case TEXT:
                GuiText.all[o[i + 2]].draw(c, o[i + 1], f(o[i + 3]), f(o[i + 4]), f(o[i + 5]));
                i += 6;
                break;
            case CLIP:
                c.save();
                c.clipRect(f(o[i + 1]), f(o[i + 2]), f(o[i + 3]), f(o[i + 4]));
                i += 5;
                break;
            case CLIP_SHAPE:
                c.save();
                c.clipPath(shape(o, i + 1));
                i += 9;
                break;
            case RESTORE:
                c.restore();
                i++;
                break;
            case FRAME:
                Bitmap b = Gui.frames[o[i + 1]];
                if (b != null) {
                    c.drawBitmap(b, f(o[i + 2]), f(o[i + 3]), image);
                }
                i += 4;
                break;
            case IMAGE:
                Bitmap picture = Gui.frames[o[i + 1]];
                float left = f(o[i + 10]);
                float top = f(o[i + 11]);
                matrix.setScale((f(o[i + 12]) - left) / picture.getWidth(), (f(o[i + 13]) - top) / picture.getHeight());
                matrix.postTranslate(left, top);
                Shader shader = new BitmapShader(picture, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP);
                shader.setLocalMatrix(matrix);
                image.setShader(shader);
                c.drawPath(shape(o, i + 2), image);
                image.setShader(null);
                i += 14;
                break;
            default:
                return;
            }
        }
    }

    // Touch. A tap clicks where the finger lifts, if that is what it went down on; the scroller
    // takes over (ACTION_CANCEL) when the finger drags the page instead. Hover styles show what is
    // under a finger that stays, as the system shows a pressed button.

    private int finger = -1;
    private int button;
    private float downX, downY, lastX, lastY;
    private boolean mouse;
    private boolean pressed;
    private boolean held;

    private final Runnable press = new Runnable() {
        @Override
        public void run() {
            pressed = true;
            Gui.pointer(Gui.HOVER, lastX, lastY, 0);
        }
    };

    private final Runnable unpress = new Runnable() {
        @Override
        public void run() {
            Gui.pointer(Gui.LEAVE, 0, 0, 0);
        }
    };

    private final Runnable hold = new Runnable() {
        @Override
        public void run() {
            held = true;
            performHapticFeedback(android.view.HapticFeedbackConstants.LONG_PRESS);
            click(downX, downY);
            offerPaste(downX, downY);
        }
    };

    private void click(float x, float y) {
        Gui.pointer(Gui.PRESS, downX, downY, 0);
        Gui.pointer(Gui.RELEASE, x, y, 0);
        if (editing) {
            showKeyboard(true); // the back button may have hidden it while the input kept focus
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            finger = e.getPointerId(0);
            mouse = e.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE;
            int buttons = e.getButtonState();
            button = !mouse ? 0 : (buttons & MotionEvent.BUTTON_SECONDARY) != 0 ? 1
                : (buttons & MotionEvent.BUTTON_TERTIARY) != 0 ? 2 : 0;
            downX = lastX = e.getX();
            downY = lastY = e.getY();
            pressed = held = false;
            removeCallbacks(unpress);
            requestFocus();
            if (paste != null) {
                paste.finish();
            }
            Gui.pointer(Gui.DOWN, downX, downY, button);
            if (Gui.locked) {
                return true;
            }
            if (mouse) {
                if (button == 0) {
                    Gui.pointer(Gui.PRESS, downX, downY, 0);
                }
                return true;
            }
            if (scroller.canScroll()) {
                postDelayed(press, ViewConfiguration.getTapTimeout());
            } else {
                press.run();
            }
            if (Gui.inputAt(downX, downY)) {
                postDelayed(hold, ViewConfiguration.getLongPressTimeout());
            }
            return true;
        }
        if (finger < 0) {
            return true;
        }
        int index = e.findPointerIndex(finger);
        boolean lifted = action == MotionEvent.ACTION_UP
            || action == MotionEvent.ACTION_POINTER_UP && e.getPointerId(e.getActionIndex()) == finger;
        if (action == MotionEvent.ACTION_MOVE && index >= 0) {
            float x = e.getX(index);
            float y = e.getY(index);
            if (x == lastX && y == lastY) {
                return true;
            }
            lastX = x;
            lastY = y;
            Gui.pointer(Gui.MOVE, x, y, button);
            if (Gui.locked) {
                return true;
            }
            if (Math.hypot(x - downX, y - downY) > ViewConfiguration.get(getContext()).getScaledTouchSlop()) {
                removeCallbacks(hold);
            }
            if (mouse || pressed) {
                Gui.pointer(Gui.HOVER, x, y, 0);
            }
        } else if (lifted || action == MotionEvent.ACTION_CANCEL) {
            finger = -1;
            boolean quick = !pressed;
            removeCallbacks(press);
            removeCallbacks(hold);
            Gui.pointer(Gui.UP, lastX, lastY, button);
            if (Gui.locked) {
                return true;
            }
            if (action == MotionEvent.ACTION_CANCEL) {
                Gui.pointer(Gui.CANCEL, 0, 0, 0);
                Gui.pointer(Gui.LEAVE, 0, 0, 0);
            } else if (mouse) {
                if (button == 0) {
                    Gui.pointer(Gui.RELEASE, lastX, lastY, 0);
                    if (editing) {
                        showKeyboard(true);
                    }
                }
            } else if (held) {
                Gui.pointer(Gui.LEAVE, 0, 0, 0);
            } else {
                if (quick) {
                    press.run();
                }
                click(lastX, lastY);
                postDelayed(unpress, quick ? PRESSED_MS : 0);
            }
        }
        return true;
    }

    // A mouse, trackpad or stylus over the page.

    @Override
    public boolean onHoverEvent(MotionEvent e) {
        if (Gui.locked) {
            return true;
        }
        lastX = e.getX();
        lastY = e.getY();
        if (e.getActionMasked() == MotionEvent.ACTION_HOVER_EXIT) {
            // Pressing a button ends the hover too, but the pointer is still there.
            if (e.getButtonState() == 0) {
                Gui.pointer(Gui.LEAVE, 0, 0, 0);
            }
        } else {
            Gui.pointer(Gui.MOVE, lastX, lastY, 0);
            Gui.pointer(Gui.HOVER, lastX, lastY, 0);
        }
        return true;
    }

    @Override
    public PointerIcon onResolvePointerIcon(MotionEvent e, int index) {
        return PointerIcon.getSystemIcon(getContext(), Gui.cursor(e.getX(index), e.getY(index)));
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent e) {
        if (e.isFromSource(InputDevice.SOURCE_JOYSTICK) && e.getActionMasked() == MotionEvent.ACTION_MOVE) {
            sticks(e);
            return true;
        }
        if (e.getActionMasked() == MotionEvent.ACTION_SCROLL) {
            Gui.wheel(e.getAxisValue(MotionEvent.AXIS_HSCROLL), -e.getAxisValue(MotionEvent.AXIS_VSCROLL));
        }
        return super.onGenericMotionEvent(e); // the scroller moves the page
    }

    // The locked pointer: a mouse is captured, and a finger's movement counts as a mouse's.

    void capture(boolean on) {
        if (Build.VERSION.SDK_INT >= 26) {
            if (on) {
                requestFocus();
                requestPointerCapture();
            } else {
                releasePointerCapture();
            }
        }
    }

    @Override
    public boolean onCapturedPointerEvent(MotionEvent e) {
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_MOVE || action == MotionEvent.ACTION_HOVER_MOVE) {
            if (e.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE)) {
                float dx = e.getX();
                float dy = e.getY();
                for (int i = 0; i < e.getHistorySize(); i++) {
                    dx += e.getHistoricalX(i);
                    dy += e.getHistoricalY(i);
                }
                Gui.motion(dx, dy);
            }
        } else if (action == MotionEvent.ACTION_BUTTON_PRESS || action == MotionEvent.ACTION_BUTTON_RELEASE) {
            int b = e.getActionButton();
            Gui.pointer(action == MotionEvent.ACTION_BUTTON_PRESS ? Gui.DOWN : Gui.UP, 0, 0,
                b == MotionEvent.BUTTON_SECONDARY ? 1 : b == MotionEvent.BUTTON_TERTIARY ? 2 : 0);
        } else if (action == MotionEvent.ACTION_SCROLL) {
            Gui.wheel(e.getAxisValue(MotionEvent.AXIS_HSCROLL), -e.getAxisValue(MotionEvent.AXIS_VSCROLL));
        }
        return true;
    }

    @Override
    public void onPointerCaptureChange(boolean captured) {
        super.onPointerCaptureChange(captured);
        if (!captured && Gui.locked) {
            Gui.unlock(); // the system took it back
        }
    }

    private final float[] axes = new float[8];

    private void sticks(MotionEvent e) {
        axes[0] = e.getAxisValue(MotionEvent.AXIS_X);
        axes[1] = e.getAxisValue(MotionEvent.AXIS_Y);
        axes[2] = e.getAxisValue(MotionEvent.AXIS_Z);
        axes[3] = e.getAxisValue(MotionEvent.AXIS_RZ);
        axes[4] = Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE));
        axes[5] = Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS));
        axes[6] = e.getAxisValue(MotionEvent.AXIS_HAT_X);
        axes[7] = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        Gui.padAxes(e.getDeviceId(), axes);
    }

    // Keys

    private static boolean fromPad(KeyEvent e) {
        return KeyEvent.isGamepadButton(e.getKeyCode())
            || e.isFromSource(InputDevice.SOURCE_GAMEPAD) && GuiActivity.isPad(e.getDevice());
    }

    /** A TV remote or another device with arrows but no letters. */
    private static boolean fromRemote(KeyEvent e) {
        InputDevice d = e.getDevice();
        return d != null && d.getKeyboardType() != InputDevice.KEYBOARD_TYPE_ALPHABETIC;
    }

    private static boolean send(int code, KeyEvent e, boolean down) {
        int flags = (e.isShiftPressed() ? Gui.SHIFT : 0) | (fromRemote(e) ? Gui.REMOTE : 0)
            | (e.getRepeatCount() > 0 ? Gui.REPEAT : 0);
        return Gui.key(code, e.getUnicodeChar(0), flags, down);
    }

    @Override
    public boolean onKeyDown(int code, KeyEvent e) {
        if (fromPad(e)) {
            Gui.padButton(e.getDeviceId(), code, true);
            return true;
        }
        if (code == KeyEvent.KEYCODE_BACK || e.isSystem()) {
            return super.onKeyDown(code, e);
        }
        if (send(code, e, true)) {
            return true;
        }
        if (editing) {
            if (code == KeyEvent.KEYCODE_V && e.isCtrlPressed()) {
                pasteClip();
                return true;
            }
            if (typing.onKeyDown(this, text, code, e)) {
                edited();
                return true;
            }
        }
        return super.onKeyDown(code, e);
    }

    @Override
    public boolean onKeyUp(int code, KeyEvent e) {
        if (fromPad(e)) {
            Gui.padButton(e.getDeviceId(), code, false);
            return true;
        }
        if (code == KeyEvent.KEYCODE_BACK || e.isSystem()) {
            return super.onKeyUp(code, e);
        }
        boolean known = send(code, e, false);
        if (editing) {
            typing.onKeyUp(this, text, code, e);
        }
        return known || super.onKeyUp(code, e);
    }

    // The focused input. Android's keyboards edit an Editable, so a copy of the text lives here:
    // what they change goes to C, and what C changes comes back through setInput.

    private static final SpannableStringBuilder text = new SpannableStringBuilder();
    private static final TextKeyListener typing = new TextKeyListener(TextKeyListener.Capitalize.NONE, false);
    private static boolean editing;
    private static boolean next; // another input follows this one

    /** Returns whether the keyboard has to start over, since what it knows is no longer true. */
    static boolean setInput(String value, int caret, boolean hasNext) {
        if (next == hasNext && Selection.getSelectionEnd(text) == caret && text.toString().equals(value)) {
            return false;
        }
        next = hasNext;
        text.replace(0, text.length(), value);
        text.clearSpans();
        Selection.setSelection(text, Math.min(caret, text.length()));
        return true;
    }

    void restartKeyboard() {
        if (editing) {
            keyboards.restartInput(this);
        }
    }

    void showKeyboard(boolean show) {
        if (show) {
            if (!editing) {
                editing = true;
                requestFocus();
                keyboards.restartInput(this);
            }
            keyboards.showSoftInput(this, 0);
        } else if (editing) {
            editing = false;
            keyboards.hideSoftInputFromWindow(getWindowToken(), 0);
            keyboards.restartInput(this);
            if (paste != null) {
                paste.finish();
            }
        }
    }

    // Another view took the keyboard: a browser.
    @Override
    protected void onFocusChanged(boolean gained, int direction, Rect previous) {
        super.onFocusChanged(gained, direction, previous);
        if (!gained && editing) {
            editing = false;
            Gui.blurred();
        }
    }

    // The window got focus: the keyboard only opens for a window that has it.
    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused && editing) {
            post(new Runnable() {
                @Override
                public void run() {
                    if (editing) {
                        keyboards.showSoftInput(GuiPage.this, 0);
                    }
                }
            });
        }
    }

    /** The keyboard changed the text or the caret. */
    void edited() {
        int at = Math.max(Selection.getSelectionEnd(text), 0);
        Gui.edited(text.toString(), at);
        keyboards.updateSelection(this, Selection.getSelectionStart(text), at,
            GuiKeyboard.getComposingSpanStart(text), GuiKeyboard.getComposingSpanEnd(text));
    }

    @Override
    public boolean onCheckIsTextEditor() {
        return editing;
    }

    @Override
    public InputConnection onCreateInputConnection(EditorInfo info) {
        if (!editing) {
            return null;
        }
        info.inputType = InputType.TYPE_CLASS_TEXT;
        info.imeOptions = (next ? EditorInfo.IME_ACTION_NEXT : EditorInfo.IME_ACTION_DONE)
            | EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_EXTRACT_UI;
        info.initialSelStart = Selection.getSelectionStart(text);
        info.initialSelEnd = Selection.getSelectionEnd(text);
        if (Build.VERSION.SDK_INT >= 30) {
            info.setInitialSurroundingText(text);
        }
        return new GuiKeyboard(this, text);
    }

    // Paste, from holding a finger on an input or Ctrl+V.

    private ActionMode paste;

    void pasteClip() {
        ClipboardManager clips = (ClipboardManager) getContext().getSystemService(Context.CLIPBOARD_SERVICE);
        ClipData clip = clips.getPrimaryClip();
        if (clip == null || clip.getItemCount() == 0) {
            return;
        }
        CharSequence s = clip.getItemAt(0).coerceToText(getContext());
        if (s == null || s.length() == 0) {
            return;
        }
        String line = s.toString().replace("\r\n", " ").replace('\n', ' ');
        int a = Math.max(Selection.getSelectionStart(text), 0);
        int b = Math.max(Selection.getSelectionEnd(text), 0);
        text.replace(Math.min(a, b), Math.max(a, b), line);
        Selection.setSelection(text, Math.min(a, b) + line.length());
        edited();
        keyboards.restartInput(this);
    }

    private void offerPaste(final float x, final float y) {
        ClipboardManager clips = (ClipboardManager) getContext().getSystemService(Context.CLIPBOARD_SERVICE);
        if (!editing || !clips.hasPrimaryClip()) {
            return;
        }
        paste = startActionMode(new ActionMode.Callback2() {
            @Override
            public boolean onCreateActionMode(ActionMode mode, Menu menu) {
                menu.add(Menu.NONE, android.R.id.paste, 0, android.R.string.paste);
                return true;
            }

            @Override
            public boolean onPrepareActionMode(ActionMode mode, Menu menu) {
                return false;
            }

            @Override
            public boolean onActionItemClicked(ActionMode mode, MenuItem item) {
                pasteClip();
                mode.finish();
                return true;
            }

            @Override
            public void onDestroyActionMode(ActionMode mode) {
                paste = null;
            }

            @Override
            public void onGetContentRect(ActionMode mode, View view, Rect out) {
                int around = ViewConfiguration.get(getContext()).getScaledTouchSlop() * 2;
                out.set((int) x - around, (int) y - around, (int) x + around, (int) y + around);
            }
        }, ActionMode.TYPE_FLOATING);
    }
}
