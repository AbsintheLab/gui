#import <UIKit/UIKit.h>
#include <stdio.h>
#include <string.h>

// Keys, and the text input the system's keyboards type into.

static int ui_key_for(UIKeyboardHIDUsage code) {
    switch (code) {
    case UIKeyboardHIDUsageKeyboardTab:          return UI_KEY_TAB;
    case UIKeyboardHIDUsageKeyboardUpArrow:      return UI_KEY_UP;
    case UIKeyboardHIDUsageKeyboardDownArrow:    return UI_KEY_DOWN;
    case UIKeyboardHIDUsageKeyboardLeftArrow:    return UI_KEY_LEFT;
    case UIKeyboardHIDUsageKeyboardRightArrow:   return UI_KEY_RIGHT;
    case UIKeyboardHIDUsageKeyboardHome:         return UI_KEY_HOME;
    case UIKeyboardHIDUsageKeyboardEnd:          return UI_KEY_END;
    case UIKeyboardHIDUsageKeyboardReturnOrEnter:
    case UIKeyboardHIDUsageKeypadEnter:          return UI_KEY_ENTER;
    case UIKeyboardHIDUsageKeyboardSpacebar:     return UI_KEY_SPACE;
    case UIKeyboardHIDUsageKeyboardEscape:       return UI_KEY_ESCAPE;
    case UIKeyboardHIDUsageKeyboardDeleteForward: return UI_KEY_DELETE;
    default:                                     return -1;
    }
}

// Names the physical key without modifiers, so Shift+W and W are both "w".
static const char *key_name(UIKey *key) {
    static char buf[16];
    UIKeyboardHIDUsage code = key.keyCode;
    if (code >= UIKeyboardHIDUsageKeyboardF1 && code <= UIKeyboardHIDUsageKeyboardF12) {
        snprintf(buf, sizeof(buf), "f%d", (int)(code - UIKeyboardHIDUsageKeyboardF1) + 1);
        return buf;
    }
    switch (code) {
    case UIKeyboardHIDUsageKeyboardSpacebar:        return "space";
    case UIKeyboardHIDUsageKeyboardLeftShift:
    case UIKeyboardHIDUsageKeyboardRightShift:      return "shift";
    case UIKeyboardHIDUsageKeyboardLeftControl:
    case UIKeyboardHIDUsageKeyboardRightControl:    return "ctrl";
    case UIKeyboardHIDUsageKeyboardLeftAlt:
    case UIKeyboardHIDUsageKeyboardRightAlt:        return "alt";
    case UIKeyboardHIDUsageKeyboardLeftGUI:
    case UIKeyboardHIDUsageKeyboardRightGUI:        return "super";
    case UIKeyboardHIDUsageKeyboardReturnOrEnter:
    case UIKeyboardHIDUsageKeypadEnter:             return "enter";
    case UIKeyboardHIDUsageKeyboardEscape:          return "escape";
    case UIKeyboardHIDUsageKeyboardTab:             return "tab";
    case UIKeyboardHIDUsageKeyboardDeleteOrBackspace: return "backspace";
    case UIKeyboardHIDUsageKeyboardUpArrow:         return "up";
    case UIKeyboardHIDUsageKeyboardDownArrow:       return "down";
    case UIKeyboardHIDUsageKeyboardLeftArrow:       return "left";
    case UIKeyboardHIDUsageKeyboardRightArrow:      return "right";
    case UIKeyboardHIDUsageKeyboardDeleteForward:   return "delete";
    case UIKeyboardHIDUsageKeyboardInsert:          return "insert";
    case UIKeyboardHIDUsageKeyboardHome:            return "home";
    case UIKeyboardHIDUsageKeyboardEnd:             return "end";
    case UIKeyboardHIDUsageKeyboardPageUp:          return "pageup";
    case UIKeyboardHIDUsageKeyboardPageDown:        return "pagedown";
    case UIKeyboardHIDUsageKeyboardCapsLock:        return "capslock";
    case UIKeyboardHIDUsageKeypadNumLock:           return "numlock";
    case UIKeyboardHIDUsageKeyboardScrollLock:      return "scrolllock";
    case UIKeyboardHIDUsageKeyboardApplication:     return "menu";
    case UIKeyboardHIDUsageKeyboardPrintScreen:     return "print";
    case UIKeyboardHIDUsageKeyboardPause:           return "pause";
    default:                                        break;
    }
    NSString *chars = key.charactersIgnoringModifiers.lowercaseString;
    if (chars.length == 0) {
        return NULL;
    }
    unichar c = [chars characterAtIndex:0];
    if (c <= 0x20 || c == 0x7F) {
        return NULL;
    }
    NSString *first = [chars substringWithRange:[chars rangeOfComposedCharacterSequenceAtIndex:0]];
    if (![first getCString:buf maxLength:sizeof(buf) encoding:NSUTF8StringEncoding]) {
        return NULL;
    }
    return buf;
}

// The proxy is what the system keyboard types into: an invisible view over the page that is first
// responder while an input is focused. It speaks UITextInput, so dead keys, IMEs, dictation and the
// hardware keyboard's editing shortcuts work, and it edits the focused input through the UI.

@interface GuiTextPosition : UITextPosition
@property(nonatomic) NSInteger offset;
@end

@implementation GuiTextPosition
+ (instancetype)at:(NSInteger)offset {
    GuiTextPosition *p = [GuiTextPosition new];
    p.offset = offset;
    return p;
}
@end

@interface GuiTextRange : UITextRange
@property(nonatomic) NSInteger from;
@property(nonatomic) NSInteger to;
@end

@implementation GuiTextRange
+ (instancetype)from:(NSInteger)from to:(NSInteger)to {
    GuiTextRange *r = [GuiTextRange new];
    r.from = MIN(from, to);
    r.to = MAX(from, to);
    return r;
}
- (UITextPosition *)start {
    return [GuiTextPosition at:self.from];
}
- (UITextPosition *)end {
    return [GuiTextPosition at:self.to];
}
- (BOOL)isEmpty {
    return self.from == self.to;
}
@end

@interface GuiTextProxy : UIView <UITextInput>
@property(nonatomic, weak) id<UITextInputDelegate> inputDelegate;
@property(nonatomic, readonly) id<UITextInputTokenizer> tokenizer;
@property(nonatomic, copy) NSDictionary<NSAttributedStringKey, id> *markedTextStyle;
@property(nonatomic) bool editing;
@property(nonatomic) NSInteger markedFrom; // UTF-16 offsets, markedLen 0 for none
@property(nonatomic) NSInteger markedLen;
@end

@implementation GuiTextProxy {
    UITextInputStringTokenizer *_tokenizer;
}

- (NSString *)text {
    size_t len, caret;
    const char *value = ui_input_value(engine_ui, &len, &caret);
    NSString *s = CFBridgingRelease(text_string(value, len));
    return s ? s : @"";
}

- (NSInteger)caret16 {
    size_t len, caret;
    const char *value = ui_input_value(engine_ui, &len, &caret);
    return utf16_count(value, caret);
}

- (size_t)bytesAt:(NSInteger)offset {
    size_t len, caret;
    const char *value = ui_input_value(engine_ui, &len, &caret);
    return utf8_offset(value, len, (int32_t)(offset < 0 ? 0 : offset));
}

- (NSInteger)clamp:(NSInteger)offset {
    NSInteger len = (NSInteger)self.text.length;
    return offset < 0 ? 0 : offset > len ? len : offset;
}

- (void)replace:(NSInteger)from to:(NSInteger)to with:(NSString *)text {
    const char *utf8 = text.UTF8String;
    self.editing = true;
    ui_input_replace(engine_ui, [self bytesAt:from], [self bytesAt:to], utf8 ? utf8 : "", utf8 ? strlen(utf8) : 0);
    self.editing = false;
}

- (BOOL)canBecomeFirstResponder {
    return YES;
}

// The system took the keyboard away (the iPad's hide key, another view): the input lets go too.
- (BOOL)resignFirstResponder {
    BOOL ok = [super resignFirstResponder];
    if (ok && engine_ui && ui_input_focused(engine_ui)) {
        ui_blur(engine_ui);
    }
    return ok;
}

- (UIView *)hitTest:(CGPoint)point withEvent:(UIEvent *)event {
    (void)point;
    (void)event;
    return nil; // touches belong to the page underneath
}

// UIKeyInput

- (BOOL)hasText {
    size_t len, caret;
    ui_input_value(engine_ui, &len, &caret);
    return len > 0;
}

- (void)insertText:(NSString *)text {
    if ([text isEqualToString:@"\n"]) { // Return: Next or Done
        self.markedLen = 0;
        if (ui_input_has_next(engine_ui)) {
            ui_input_next(engine_ui);
        } else {
            ui_blur(engine_ui);
        }
        return;
    }
    if ([text isEqualToString:@"\t"]) { // the iPad's on-screen keyboard has it too
        self.markedLen = 0;
        ui_key(engine_ui, UI_KEY_TAB, false);
        return;
    }
    NSInteger from = self.markedLen ? self.markedFrom : [self caret16];
    NSInteger to = self.markedLen ? self.markedFrom + self.markedLen : from;
    self.markedLen = 0;
    [self replace:from to:to with:text];
}

- (void)deleteBackward {
    if (self.markedLen) {
        NSInteger from = self.markedFrom, to = from + self.markedLen;
        self.markedLen = 0;
        [self replace:from to:to with:@""];
        return;
    }
    NSInteger caret = [self caret16];
    if (caret == 0) {
        return;
    }
    NSRange r = [self.text rangeOfComposedCharacterSequenceAtIndex:(NSUInteger)caret - 1];
    [self replace:(NSInteger)r.location to:caret with:@""];
}

// UITextInputTraits: inputs here hold anything, so the keyboard changes nothing by itself.

- (UITextAutocorrectionType)autocorrectionType {
    return UITextAutocorrectionTypeNo;
}
- (UITextAutocapitalizationType)autocapitalizationType {
    return UITextAutocapitalizationTypeNone;
}
- (UITextSpellCheckingType)spellCheckingType {
    return UITextSpellCheckingTypeNo;
}
- (UITextSmartQuotesType)smartQuotesType {
    return UITextSmartQuotesTypeNo;
}
- (UITextSmartDashesType)smartDashesType {
    return UITextSmartDashesTypeNo;
}
- (UITextSmartInsertDeleteType)smartInsertDeleteType {
    return UITextSmartInsertDeleteTypeNo;
}
- (UIReturnKeyType)returnKeyType {
    return engine_ui && ui_input_has_next(engine_ui) ? UIReturnKeyNext : UIReturnKeyDone;
}
- (UITextInlinePredictionType)inlinePredictionType API_AVAILABLE(ios(17.0)) {
    return UITextInlinePredictionTypeNo;
}

// UITextInput

- (NSString *)textInRange:(UITextRange *)range {
    GuiTextRange *r = (GuiTextRange *)range;
    NSString *text = self.text;
    NSInteger from = [self clamp:r.from], to = [self clamp:r.to];
    return [text substringWithRange:NSMakeRange((NSUInteger)from, (NSUInteger)(to - from))];
}

- (void)replaceRange:(UITextRange *)range withText:(NSString *)text {
    GuiTextRange *r = (GuiTextRange *)range;
    self.markedLen = 0;
    [self replace:[self clamp:r.from] to:[self clamp:r.to] with:text];
}

// Inputs have no selection, so a range is the caret at its end.
- (UITextRange *)selectedTextRange {
    NSInteger caret = [self caret16];
    return [GuiTextRange from:caret to:caret];
}

- (void)setSelectedTextRange:(UITextRange *)range {
    if (!range) {
        return;
    }
    self.editing = true;
    ui_input_set_caret(engine_ui, [self bytesAt:[self clamp:((GuiTextRange *)range).to]]);
    self.editing = false;
}

- (UITextRange *)markedTextRange {
    return self.markedLen ? [GuiTextRange from:self.markedFrom to:self.markedFrom + self.markedLen] : nil;
}

// Text being composed (a dead key, an IME) goes into the input as it is, replaced as it changes.
- (void)setMarkedText:(NSString *)text selectedRange:(NSRange)selected {
    NSInteger from = self.markedLen ? self.markedFrom : [self caret16];
    NSInteger to = self.markedLen ? self.markedFrom + self.markedLen : from;
    text = text ? text : @"";
    [self replace:from to:to with:text];
    self.markedFrom = from;
    self.markedLen = (NSInteger)text.length;
    if (selected.location != NSNotFound && (NSInteger)NSMaxRange(selected) <= self.markedLen) {
        self.editing = true;
        ui_input_set_caret(engine_ui, [self bytesAt:from + (NSInteger)NSMaxRange(selected)]);
        self.editing = false;
    }
}

- (void)unmarkText {
    self.markedLen = 0;
}

- (UITextPosition *)beginningOfDocument {
    return [GuiTextPosition at:0];
}

- (UITextPosition *)endOfDocument {
    return [GuiTextPosition at:(NSInteger)self.text.length];
}

- (UITextRange *)textRangeFromPosition:(UITextPosition *)from toPosition:(UITextPosition *)to {
    return [GuiTextRange from:((GuiTextPosition *)from).offset to:((GuiTextPosition *)to).offset];
}

- (UITextPosition *)positionFromPosition:(UITextPosition *)position offset:(NSInteger)offset {
    NSInteger at = ((GuiTextPosition *)position).offset + offset;
    if (at < 0 || at > (NSInteger)self.text.length) {
        return nil;
    }
    return [GuiTextPosition at:at];
}

// One line of text: up and down go to its ends, left and right step whole characters.
- (UITextPosition *)positionFromPosition:(UITextPosition *)position inDirection:(UITextLayoutDirection)direction offset:(NSInteger)offset {
    NSString *text = self.text;
    NSInteger at = [self clamp:((GuiTextPosition *)position).offset];
    switch (direction) {
    case UITextLayoutDirectionUp:
        return [GuiTextPosition at:0];
    case UITextLayoutDirectionDown:
        return [GuiTextPosition at:(NSInteger)text.length];
    case UITextLayoutDirectionLeft:
        for (NSInteger i = 0; i < offset && at > 0; i++) {
            at = (NSInteger)[text rangeOfComposedCharacterSequenceAtIndex:(NSUInteger)at - 1].location;
        }
        break;
    case UITextLayoutDirectionRight:
        for (NSInteger i = 0; i < offset && at < (NSInteger)text.length; i++) {
            at = (NSInteger)NSMaxRange([text rangeOfComposedCharacterSequenceAtIndex:(NSUInteger)at]);
        }
        break;
    }
    return [GuiTextPosition at:at];
}

- (NSComparisonResult)comparePosition:(UITextPosition *)position toPosition:(UITextPosition *)other {
    NSInteger a = ((GuiTextPosition *)position).offset, b = ((GuiTextPosition *)other).offset;
    return a < b ? NSOrderedAscending : a > b ? NSOrderedDescending : NSOrderedSame;
}

- (NSInteger)offsetFromPosition:(UITextPosition *)from toPosition:(UITextPosition *)to {
    return ((GuiTextPosition *)to).offset - ((GuiTextPosition *)from).offset;
}

- (id<UITextInputTokenizer>)tokenizer {
    if (!_tokenizer) {
        _tokenizer = [[UITextInputStringTokenizer alloc] initWithTextInput:self];
    }
    return _tokenizer;
}

- (UITextPosition *)positionWithinRange:(UITextRange *)range farthestInDirection:(UITextLayoutDirection)direction {
    GuiTextRange *r = (GuiTextRange *)range;
    bool back = direction == UITextLayoutDirectionLeft || direction == UITextLayoutDirectionUp;
    return [GuiTextPosition at:back ? r.from : r.to];
}

- (UITextRange *)characterRangeByExtendingPosition:(UITextPosition *)position inDirection:(UITextLayoutDirection)direction {
    NSInteger at = ((GuiTextPosition *)position).offset;
    bool back = direction == UITextLayoutDirectionLeft || direction == UITextLayoutDirectionUp;
    return [GuiTextRange from:at to:[self clamp:back ? at - 1 : at + 1]];
}

- (NSWritingDirection)baseWritingDirectionForPosition:(UITextPosition *)position inDirection:(UITextStorageDirection)direction {
    (void)position;
    (void)direction;
    return NSWritingDirectionLeftToRight;
}

- (void)setBaseWritingDirection:(NSWritingDirection)writingDirection forRange:(UITextRange *)range {
    (void)writingDirection;
    (void)range;
}

// The proxy covers the page, so its points are the page's.
- (CGRect)caretAt:(NSInteger)offset {
    Rect r = ui_input_caret(engine_ui, [self bytesAt:offset]);
    return CGRectMake(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

- (CGRect)caretRectForPosition:(UITextPosition *)position {
    return [self caretAt:((GuiTextPosition *)position).offset];
}

- (CGRect)firstRectForRange:(UITextRange *)range {
    GuiTextRange *r = (GuiTextRange *)range;
    return CGRectUnion([self caretAt:r.from], [self caretAt:r.to]);
}

- (NSArray<UITextSelectionRect *> *)selectionRectsForRange:(UITextRange *)range {
    (void)range;
    return @[];
}

- (UITextPosition *)closestPositionToPoint:(CGPoint)point {
    size_t len, caret;
    const char *value = ui_input_value(engine_ui, &len, &caret);
    return [GuiTextPosition at:utf16_count(value, ui_input_offset_at(engine_ui, (float)point.x))];
}

- (UITextPosition *)closestPositionToPoint:(CGPoint)point withinRange:(UITextRange *)range {
    GuiTextRange *r = (GuiTextRange *)range;
    NSInteger at = ((GuiTextPosition *)[self closestPositionToPoint:point]).offset;
    return [GuiTextPosition at:MAX(r.from, MIN(r.to, at))];
}

- (UITextRange *)characterRangeAtPoint:(CGPoint)point {
    NSInteger at = ((GuiTextPosition *)[self closestPositionToPoint:point]).offset;
    return [GuiTextRange from:at to:[self clamp:at + 1]];
}

// Holding the space bar moves the caret: point is where it is taken to.

- (void)beginFloatingCursorAtPoint:(CGPoint)point {
    (void)point;
}

- (void)updateFloatingCursorAtPoint:(CGPoint)point {
    self.editing = true;
    ui_input_set_caret(engine_ui, ui_input_offset_at(engine_ui, (float)point.x));
    self.editing = false;
}

- (void)endFloatingCursor {
}

// Paste, from the edit menu or Cmd+V. The system asks before an app reads the pasteboard on its
// own; these two come from the system's own paste command, so they never ask.

- (BOOL)canPerformAction:(SEL)action withSender:(id)sender {
    (void)sender;
    if (action == @selector(paste:)) {
        return [UIPasteboard generalPasteboard].hasStrings;
    }
    return NO;
}

- (void)paste:(id)sender {
    (void)sender;
    NSString *text = [UIPasteboard generalPasteboard].string;
    if (text.length) {
        [self insertText:[text stringByReplacingOccurrencesOfString:@"\n" withString:@" "]];
    }
}

// Tab moves focus, Escape lets go, and Home, End and Delete, which a custom input does not get from
// the text system, are the UI's. The rest is passed on for the system to type.
- (void)pressesBegan:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
    NSMutableSet *rest = [NSMutableSet set];
    for (UIPress *p in presses) {
        int key = p.key ? ui_key_for(p.key.keyCode) : -1;
        if (self.markedLen) {
            key = -1; // the text being composed has its own use for them
        }
        switch (key) {
        case UI_KEY_TAB:
        case UI_KEY_HOME:
        case UI_KEY_END:
        case UI_KEY_DELETE:
            ui_key(engine_ui, key, (p.key.modifierFlags & UIKeyModifierShift) != 0);
            break;
        case UI_KEY_ESCAPE:
            ui_blur(engine_ui);
            break;
        default:
            [rest addObject:p];
        }
    }
    if (rest.count) {
        [super pressesBegan:rest withEvent:event];
    }
}

@end

static GuiTextProxy *engine_proxy;
