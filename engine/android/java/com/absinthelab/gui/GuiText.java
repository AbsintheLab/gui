package com.absinthelab.gui;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import java.text.BreakIterator;

/** A text C measured and draws by its id, in the system font at the size people chose. */
final class GuiText {
    private static final float SIZE_SP = 16;

    static final TextPaint paint = new TextPaint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
    static GuiText[] all = new GuiText[256];

    private final String text;
    private int[] starts; // where each line begins, or null for a single line

    private GuiText(String text) {
        this.text = text;
        int lines = 1;
        for (int i = text.indexOf('\n'); i >= 0; i = text.indexOf('\n', i + 1)) {
            lines++;
        }
        if (lines > 1) {
            starts = new int[lines];
            for (int i = 1; i < lines; i++) {
                starts[i] = text.indexOf('\n', starts[i - 1]) + 1;
            }
        }
    }

    private static float density;

    /** Returns whether the display or the text size is not what the texts were measured for. */
    static boolean load(Context context) {
        DisplayMetrics display = context.getResources().getDisplayMetrics();
        float size = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, SIZE_SP, display);
        if (display.density == density && size == paint.getTextSize()) {
            return false;
        }
        density = display.density;
        paint.setTextSize(size);
        return true;
    }

    /** The line's height and its baseline, which is also what C spaces lines by. */
    static int[] metrics() {
        Paint.FontMetricsInt m = paint.getFontMetricsInt();
        return new int[] { m.descent - m.ascent + m.leading, -m.ascent };
    }

    private int lines() {
        return starts == null ? 1 : starts.length;
    }

    private int end(int line) {
        int end = line + 1 < lines() ? starts[line + 1] : text.length();
        int start = starts == null ? 0 : starts[line];
        while (end > start && (text.charAt(end - 1) == '\n' || text.charAt(end - 1) == '\r')) {
            end--;
        }
        return end;
    }

    /**
     * Shapes many texts at once: info holds an id and a length for each, chars their text end to
     * end. Replaces them with the width's bits and the number of lines.
     */
    static void shape(char[] chars, int[] info) {
        int at = 0;
        for (int i = 0; i < info.length; i += 2) {
            int id = info[i];
            int len = info[i + 1];
            if (id >= all.length) {
                all = java.util.Arrays.copyOf(all, Math.max(id + 1, all.length * 2));
            }
            GuiText t = new GuiText(new String(chars, at, len));
            at += len;
            all[id] = t;
            float width = 0;
            if (t.starts == null) {
                width = paint.measureText(t.text);
            } else {
                for (int j = 0; j < t.starts.length; j++) {
                    width = Math.max(width, paint.measureText(t.text, t.starts[j], t.end(j)));
                }
            }
            info[i] = Float.floatToRawIntBits(width);
            info[i + 1] = t.lines();
        }
    }

    /** Breaks a text into lines of at most limit pixels: the width's bits and the number of lines. */
    static long wrap(int id, int limit) {
        String text = all[id].text;
        GuiText t = new GuiText(text);
        all[id] = t;
        float width = 0;
        if (limit > 0) {
            StaticLayout l = StaticLayout.Builder.obtain(text, 0, text.length(), paint, limit)
                .setBreakStrategy(Layout.BREAK_STRATEGY_SIMPLE)
                .setHyphenationFrequency(Layout.HYPHENATION_FREQUENCY_NONE)
                .setIncludePad(false)
                .build();
            int n = l.getLineCount();
            t.starts = new int[n];
            for (int i = 0; i < n; i++) {
                t.starts[i] = l.getLineStart(i);
                width = Math.max(width, l.getLineMax(i));
            }
        } else {
            for (int i = 0; i < t.lines(); i++) {
                width = Math.max(width, paint.measureText(text, t.starts == null ? 0 : t.starts[i], t.end(i)));
            }
        }
        return ((long) Float.floatToRawIntBits((float) Math.ceil(width)) << 32) | t.lines();
    }

    static float caret(int id, int at) {
        String s = all[id].text;
        return paint.getRunAdvance(s, 0, s.length(), 0, s.length(), false, Math.min(at, s.length()));
    }

    static int hit(int id, float x) {
        String s = all[id].text;
        return paint.getOffsetForAdvance(s, 0, s.length(), 0, s.length(), false, x);
    }

    /** The edge of the character people see before or after at. */
    static int step(int id, int at, boolean forward) {
        BreakIterator it = BreakIterator.getCharacterInstance();
        it.setText(all[id].text);
        int to = forward ? it.following(at) : it.preceding(at);
        return to == BreakIterator.DONE ? at : to;
    }

    void draw(Canvas c, float x, float y, float lineHeight) {
        if (starts == null) {
            c.drawText(text, x, y, paint);
            return;
        }
        for (int i = 0; i < starts.length; i++) {
            int end = end(i);
            if (end > starts[i]) {
                c.drawText(text, starts[i], end, x, y + i * lineHeight, paint);
            }
        }
    }
}
