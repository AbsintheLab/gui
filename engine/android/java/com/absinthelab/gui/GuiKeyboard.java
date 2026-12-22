package com.absinthelab.gui;

import android.text.Editable;
import android.text.Selection;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.ExtractedText;
import android.view.inputmethod.ExtractedTextRequest;

/** What the on-screen keyboard types into: accents, suggestions, dictation and other languages. */
final class GuiKeyboard extends BaseInputConnection {
    private final GuiPage page;
    private final Editable text;
    private int batch;

    GuiKeyboard(GuiPage page, Editable text) {
        super(page, true);
        this.page = page;
        this.text = text;
    }

    @Override
    public Editable getEditable() {
        return text;
    }

    private boolean tell(boolean ok) {
        if (batch == 0) {
            page.edited();
        }
        return ok;
    }

    @Override
    public boolean beginBatchEdit() {
        batch++;
        return true;
    }

    // Tells about every edit made in a batch, also by methods newer than this class (replaceText).
    @Override
    public boolean endBatchEdit() {
        if (batch > 0 && --batch == 0) {
            page.edited();
        }
        return batch > 0;
    }

    @Override
    public boolean commitText(CharSequence s, int caret) {
        if (s.length() == 1 && s.charAt(0) == '\n') { // some keyboards type Enter as a line break
            finishComposingText();
            Gui.done();
            return true;
        }
        return tell(super.commitText(s, caret));
    }

    @Override
    public boolean setComposingText(CharSequence s, int caret) {
        return tell(super.setComposingText(s, caret));
    }

    @Override
    public boolean setComposingRegion(int start, int end) {
        return tell(super.setComposingRegion(start, end));
    }

    @Override
    public boolean finishComposingText() {
        return tell(super.finishComposingText());
    }

    @Override
    public boolean deleteSurroundingText(int before, int after) {
        return tell(super.deleteSurroundingText(before, after));
    }

    @Override
    public boolean deleteSurroundingTextInCodePoints(int before, int after) {
        return tell(super.deleteSurroundingTextInCodePoints(before, after));
    }

    @Override
    public boolean setSelection(int start, int end) {
        return tell(super.setSelection(start, end));
    }

    @Override
    public boolean performEditorAction(int action) {
        Gui.done();
        return true;
    }

    @Override
    public boolean performContextMenuAction(int id) {
        if (id == android.R.id.paste || id == android.R.id.pasteAsPlainText) {
            page.pasteClip();
            return true;
        }
        return false;
    }

    @Override
    public ExtractedText getExtractedText(ExtractedTextRequest request, int flags) {
        ExtractedText e = new ExtractedText();
        e.text = text.toString();
        e.partialStartOffset = e.partialEndOffset = -1;
        e.selectionStart = Math.max(Selection.getSelectionStart(text), 0);
        e.selectionEnd = Math.max(Selection.getSelectionEnd(text), 0);
        e.flags = ExtractedText.FLAG_SINGLE_LINE;
        return e;
    }
}
