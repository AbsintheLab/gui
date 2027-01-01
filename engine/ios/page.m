#import <IOSurface/IOSurfaceObjC.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#include <math.h>
#include <string.h>

// The window's views. The system's scroller moves the page, which is drawn in tiles that are kept
// while it scrolls, so only what comes into view is drawn. Vulkan views lie over the tiles, and
// browsers over everything.

#define TILE_HEIGHT   256.0
#define TILE_MARGIN   256.0 // drawn beyond the window, so it is there when it scrolls in
#define FRAME_BUFFERS 3
#define FLING_STOP    0.05  // a finger that lands this soon (s) after a fling moved the page stopped it

static bool    mouse_wanted;   // the app uses the mouse lock
static bool    mouse_locked;
static bool    window_visible; // in the foreground, where the GPU may be used
static int32_t window_fps;     // cap for Vulkan views, or 0
static UIView *window_strip;   // under the status bar while the page is scrolled, in the page's color

// Draws one row of the page, or what the page has above a Vulkan view.
@interface GuiTile : UIView
@property(nonatomic) NSInteger   row;   // -1 for a spare one
@property(nonatomic) const Node *under; // the Vulkan view this lies on
@end

@implementation GuiTile

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    self.userInteractionEnabled = NO;
    self.contentMode = UIViewContentModeRedraw;
    return self;
}

- (CGPoint)corner {
    return self.under ? self.superview.frame.origin : self.frame.origin;
}

- (void)drawRect:(CGRect)dirty {
    if (!engine_ui) {
        return;
    }
    CGPoint at = [self corner];
    dirty = CGRectOffset(dirty, at.x, at.y);
    Rect r = { (float)CGRectGetMinX(dirty), (float)CGRectGetMinY(dirty), (float)CGRectGetMaxX(dirty),
               (float)CGRectGetMaxY(dirty) };
    canvas = UIGraphicsGetCurrentContext();
    CGContextTranslateCTM(canvas, -at.x, -at.y);
    if (self.under) {
        ui_paint_above(engine_ui, self.under, r);
    } else {
        set_fill(over_white(engine_ui->background));
        CGContextFillRect(canvas, dirty);
        ui_paint(engine_ui, r);
    }
    canvas = NULL;
}

// r is in the page; glyphs may stick out of it a little.
- (void)redraw:(Rect)r {
    if (self.hidden) {
        return;
    }
    CGPoint at = [self corner];
    CGRect all = self.bounds;
    CGFloat left = MAX(r.left - 2 - at.x, 0), right = MIN(r.right + 2 - at.x, all.size.width);
    CGFloat top = MAX(r.top - 2 - at.y, 0), bottom = MIN(r.bottom + 2 - at.y, all.size.height);
    if (left < right && top < bottom) {
        [self setNeedsDisplayInRect:CGRectMake(left, top, right - left, bottom - top)];
    }
}

@end

// A Vulkan view's pixels, in memory the display reads directly, and over them what the page has
// above the view.
@interface GuiFrame : UIView
@end

@implementation GuiFrame {
    IOSurface    *_buffers[FRAME_BUFFERS];
    IOSurface    *_shown;
    CAShapeLayer *_corners;
    GuiTile      *_above;
}

- (void)place:(const Node *)n {
    CGRect box = snap(engine_ui, frame_box(n));
    self.frame = box;
    self.hidden = n->hidden;
    self.opaque = (n->style.background_color & 0xFF) == 0xFF;

    Radii r;
    CGRect seen = frame_seen(engine_ui, n, &r);
    bool even = uniform(r) && CGRectEqualToRect(seen, box);
    self.layer.cornerRadius = even ? r.top_left : 0;
    self.layer.masksToBounds = even && r.top_left > 0;
    if (even) {
        self.layer.mask = _corners = nil;
    } else {
        if (!_corners) {
            self.layer.mask = _corners = [CAShapeLayer layer];
        }
        CGPathRef path = shape_create(CGRectOffset(seen, -box.origin.x, -box.origin.y), r);
        _corners.path = path;
        CGPathRelease(path);
    }

    bool covered = ui_covered(engine_ui, n);
    if (covered && !_above) {
        _above = [[GuiTile alloc] initWithFrame:self.bounds];
        _above.opaque = NO;
        [self addSubview:_above];
    }
    _above.under = n;
    _above.hidden = !covered;
    _above.frame = self.bounds;
}

- (void)redraw:(Rect)r {
    [_above redraw:r];
}

// A buffer the display is done with, or nil while all are on their way to it.
- (IOSurface *)bufferOfWidth:(int)width height:(int)height {
    for (int i = 0; i < FRAME_BUFFERS; i++) {
        IOSurface *b = _buffers[i];
        if (!b || b.width != width || b.height != height) {
            b = [[IOSurface alloc] initWithProperties:@{
                IOSurfacePropertyKeyWidth: @(width),
                IOSurfacePropertyKeyHeight: @(height),
                IOSurfacePropertyKeyBytesPerElement: @4,
                IOSurfacePropertyKeyPixelFormat: @((uint32_t)kCVPixelFormatType_32BGRA),
            }];
            if (b) {
                CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                CFPropertyListRef srgb = CGColorSpaceCopyPropertyList(space);
                IOSurfaceSetValue((__bridge IOSurfaceRef)b, kIOSurfaceColorSpace, srgb);
                CFRelease(srgb);
                CGColorSpaceRelease(space);
            }
            return _buffers[i] = b;
        }
        if (b != _shown && !b.inUse) {
            return b;
        }
    }
    return nil;
}

- (void)render:(const Node *)n {
    int width = (int)lround(self.bounds.size.width * engine_ui->scale);
    int height = (int)lround(self.bounds.size.height * engine_ui->scale);
    IOSurface *to = width > 0 && height > 0 ? [self bufferOfWidth:width height:height] : nil;
    if (!to || [to lockWithOptions:0 seed:NULL] != 0) {
        return;
    }
    bool drawn = vkview_render(n->vk, width, height, ui_clock() - n->vk_start, n->style.background_color,
                               to.baseAddress, (int)to.bytesPerRow);
    [to unlockWithOptions:0 seed:NULL];
    if (!drawn) {
        return;
    }
    self.layer.contents = _shown = to;
    if (n->on_frame && engine_ui->handler) {
        engine_ui->handler(n->on_frame);
    }
}

@end

// The page: turns touches, the pointer and keys into the UI's events. Its points are the UI's.
@interface GuiPage : UIView <UIGestureRecognizerDelegate, UIPointerInteractionDelegate>
@property(nonatomic, readonly) UIView *tiles;
@property(nonatomic, readonly) UIView *frames;
- (void)cancelTouch;
@end

@interface GuiScroll : UIScrollView <UIScrollViewDelegate>
@end

static GuiPage   *engine_page;
static GuiScroll *engine_scroll;

@implementation GuiScroll {
    NSInteger      _first, _last; // the rows that have a tile
    CGFloat        _width;        // of the tiles
    bool           _changed;      // the Vulkan views have to be placed again
    bool           _by_finger;
    CFTimeInterval _flung;        // when a fling last moved the page
    CADisplayLink *_link;
    bool           _animating;
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    _last = -1;
    self.delegate = self;
    self.delaysContentTouches = NO;
    self.showsHorizontalScrollIndicator = NO;
    self.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever; // the page has the insets
    self.automaticallyAdjustsScrollIndicatorInsets = NO;
    self.keyboardDismissMode = UIScrollViewKeyboardDismissModeInteractive;
    _link = [CADisplayLink displayLinkWithTarget:self selector:@selector(tick:)];
    _link.paused = YES;
    [_link addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
    return self;
}

// The page changed: it is laid out before the next frame.
- (void)change {
    _changed = true;
    [self setNeedsLayout];
}

- (void)redraw:(Rect)r {
    for (GuiTile *t in engine_page.tiles.subviews) {
        [t redraw:r];
    }
    NSArray<UIView *> *frames = engine_page.frames.subviews;
    for (GuiFrame *f in frames) {
        [f redraw:r];
    }
    if (frames.count) {
        [self change]; // what is above a Vulkan view may be another thing now
    }
}

- (void)layoutSubviews {
    [super layoutSubviews];
    if (!engine_ui) {
        return;
    }
    ui_flush(engine_ui);
    [self fit];
    [UIView performWithoutAnimation:^{
        [self cover];
        if (self->_changed) {
            self->_changed = false;
            [self placeFrames];
            [self shareTopTap];
        }
    }];
}

// A tap on the status bar goes to the page's top, or to a browser's when the page does not scroll:
// it does nothing while two of them want it.
- (void)shareTopTap {
    for (UIView *v in engine_page.subviews) {
        if ([v isKindOfClass:[WKWebView class]]) {
            ((WKWebView *)v).scrollView.scrollsToTop = !self.scrollEnabled;
        }
    }
}

- (void)goTo:(float)y animated:(bool)animated {
    [self fit]; // the page may have just grown
    _by_finger = false;
    [self setContentOffset:CGPointMake(0, y) animated:animated];
}

// Takes the page's size.
- (void)fit {
    if (!engine_ui) {
        return;
    }
    CGRect page = CGRectMake(0, 0, self.bounds.size.width, ui_page_height(engine_ui));
    if (!CGRectEqualToRect(page, engine_page.frame)) {
        engine_page.frame = page;
        engine_proxy.frame = page;
        self.contentSize = page.size;
    }
    CGFloat end = MAX(page.size.height - self.bounds.size.height, 0);
    bool scrolls = end > 0.5 && !mouse_locked;
    if (self.scrollEnabled != scrolls) {
        self.scrollEnabled = self.scrollsToTop = scrolls;
    }
    if (self.contentOffset.y > end && !self.tracking && !self.decelerating) {
        self.contentOffset = CGPointMake(0, end);
    }
}

// Gives a tile to every row in or near the window, taking it from the rows that left.
- (void)cover {
    CGFloat width = self.bounds.size.width, top = self.contentOffset.y;
    CGFloat margin = MAX(TILE_MARGIN, engine_ui->keyboard); // the page moves up to that much as it opens
    NSInteger rows = (NSInteger)ceil(self.contentSize.height / TILE_HEIGHT);
    NSInteger first = MAX((NSInteger)floor((top - margin) / TILE_HEIGHT), 0);
    NSInteger last = MIN((NSInteger)floor((top + self.bounds.size.height + margin) / TILE_HEIGHT), rows - 1);
    if (first == _first && last == _last && width == _width) {
        return;
    }
    bool resized = width != _width;
    _first = first;
    _last = last;
    _width = width;

    NSMutableArray<GuiTile *> *spare = [NSMutableArray new];
    NSMutableIndexSet *missing = [NSMutableIndexSet new];
    if (first <= last) {
        [missing addIndexesInRange:NSMakeRange((NSUInteger)first, (NSUInteger)(last - first + 1))];
    }
    for (GuiTile *t in engine_page.tiles.subviews) {
        if (t.row >= first && t.row <= last && !resized) {
            [missing removeIndex:(NSUInteger)t.row];
        } else {
            [spare addObject:t];
        }
    }
    [missing enumerateIndexesUsingBlock:^(NSUInteger row, BOOL *stop) {
        (void)stop;
        GuiTile *t = spare.lastObject;
        if (t) {
            [spare removeLastObject];
        } else {
            t = [[GuiTile alloc] initWithFrame:CGRectZero];
            [engine_page.tiles addSubview:t];
        }
        t.row = (NSInteger)row;
        t.frame = CGRectMake(0, row * TILE_HEIGHT, width, TILE_HEIGHT);
        t.hidden = NO;
        [t setNeedsDisplay];
    }];
    for (GuiTile *t in spare) {
        if (t == spare.firstObject) { // one is kept: scrolling needs one more every now and then
            t.row = -1;
            t.hidden = YES;
        } else {
            [t removeFromSuperview];
        }
    }
}

- (void)placeFrames {
    UIView *frames = engine_page.frames;
    NSInteger at = 0;
    for (size_t i = 0; i < engine_ui->nodes_len; i++) {
        Node *n = &engine_ui->nodes[engine_ui->order[i]];
        if (!n->vk) {
            continue;
        }
        GuiFrame *f = (__bridge GuiFrame *)n->frame.view;
        bool created = !f;
        if (created) {
            f = [[GuiFrame alloc] initWithFrame:CGRectZero];
            n->frame.view = (void *)CFBridgingRetain(f);
        }
        if (at >= (NSInteger)frames.subviews.count || frames.subviews[(NSUInteger)at] != f) {
            [frames insertSubview:f atIndex:at];
        }
        at++;
        [f place:n];
        if (created) {
            [self renderNode:n]; // the page never shows without it
        }
    }
}

- (void)renderNode:(const Node *)n {
    Rect window = { 0, engine_ui->scroll_y, engine_ui->width, engine_ui->scroll_y + engine_ui->height };
    if (window_visible && n->frame.view && !n->hidden && overlaps(&n->rect, &window)) {
        [(__bridge GuiFrame *)n->frame.view render:n];
    }
}

- (void)tick:(CADisplayLink *)link {
    (void)link;
    for (size_t i = 0; engine_ui && i < engine_ui->nodes_len; i++) {
        [self renderNode:&engine_ui->nodes[i]];
    }
}

// Runs the display link while a Vulkan view is on screen.
- (void)runLink {
    bool run = _animating && window_visible;
    if (run) {
        float most = (float)self.window.screen.maximumFramesPerSecond;
        float fps = window_fps > 0 ? (float)window_fps : most;
        _link.preferredFrameRateRange = fps > 0 ? CAFrameRateRangeMake(minf(fps, 60), fps, fps)
                                                : CAFrameRateRangeDefault;
    }
    _link.paused = !run;
}

- (void)animate:(bool)on {
    _animating = on;
    [self runLink];
}

- (bool)stoppedFling {
    return CACurrentMediaTime() - _flung < FLING_STOP;
}

// A finger that scrolls counts as a wheel for Go; a real wheel is reported by the page.

- (void)scrollViewWillBeginDragging:(UIScrollView *)view {
    _by_finger = view.panGestureRecognizer.numberOfTouches > 0;
}

- (void)scrollViewDidEndDragging:(UIScrollView *)view willDecelerate:(BOOL)decelerates {
    (void)view;
    _by_finger = _by_finger && decelerates;
}

- (void)scrollViewDidEndDecelerating:(UIScrollView *)view {
    (void)view;
    _by_finger = false;
}

- (void)scrollViewDidScroll:(UIScrollView *)view {
    float y = (float)view.contentOffset.y;
    window_strip.hidden = y <= 0;
    if (!engine_ui) {
        return;
    }
    if (_by_finger) {
        engine_mouse(GUI_MOUSE_SCROLL, 0, (y - engine_ui->scroll_y) / (engine_ui->font.line_height * 3));
    }
    if (view.decelerating) {
        _flung = CACurrentMediaTime();
    }
    ui_scrolled(engine_ui, y);
}

@end

static void host_mouse_lock(bool lock);

@implementation GuiPage {
    // The finger that drives the UI; other fingers are ignored.
    __weak UITouch *_touch;
    const char     *_button;
    bool            _pointer; // a mouse or trackpad, not a finger
    bool            _ignored; // the touch is no tap: it stopped a fling, or the mouse is locked
    CGPoint         _start;
    CGPoint         _last;    // in the window, as Go sees it
    bool            _hovers;
    CGPoint         _wheel_last;
    UIPanGestureRecognizer       *_wheel;
    UILongPressGestureRecognizer *_hold;
    UIEditMenuInteraction        *_menu API_AVAILABLE(ios(16.0));
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    _tiles = [UIView new];
    _frames = [UIView new];
    _tiles.userInteractionEnabled = _frames.userInteractionEnabled = NO;
    [self addSubview:_tiles];
    [self addSubview:_frames];

    UIHoverGestureRecognizer *hover = [[UIHoverGestureRecognizer alloc] initWithTarget:self action:@selector(hover:)];
    [self addGestureRecognizer:hover];

    // Tells Go about trackpads and wheels, while the scroller moves the page.
    _wheel = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(wheel:)];
    _wheel.allowedScrollTypesMask = UIScrollTypeMaskAll;
    _wheel.allowedTouchTypes = @[];
    _wheel.delegate = self;
    [self addGestureRecognizer:_wheel];

    _hold = [[UILongPressGestureRecognizer alloc] initWithTarget:self action:@selector(hold:)];
    _hold.delegate = self;
    [self addGestureRecognizer:_hold];

    [self addInteraction:[[UIPointerInteraction alloc] initWithDelegate:self]];
    return self;
}

- (BOOL)canBecomeFirstResponder {
    return YES;
}

- (void)didMoveToWindow {
    [super didMoveToWindow];
    if (self.window && engine_ui && !ui_input_focused(engine_ui)) {
        [self becomeFirstResponder];
    }
}

static CGPoint in_window(CGPoint p) {
    return CGPointMake(p.x, p.y - engine_ui->scroll_y);
}

// Touches. A tap clicks where the finger lifts, if that is on what it went down on. A finger that
// drags the page belongs to the scroller, which cancels the touch. Hover styles show what the finger
// is on while it is down.

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    UITouch *t = touches.anyObject;
    if (_touch || !t || !engine_ui) {
        return;
    }
    CGPoint p = [t locationInView:self];
    _touch = t;
    _start = p;
    _last = in_window(p);
    _pointer = t.type == UITouchTypeIndirectPointer;
    _button = _pointer && (event.buttonMask & UIEventButtonMaskSecondary) ? "mouseright" : "mouseleft";
    _ignored = mouse_locked || (!_pointer && [engine_scroll stoppedFling]);
    engine_key(_button, true);
    if (mouse_wanted && !mouse_locked) {
        engine_mouse_motion(0, 0, _last.x, _last.y);
    }
    if (_ignored) {
        return;
    }
    if (!_pointer) {
        ui_mouse_move(engine_ui, (float)p.x, (float)p.y);
    } else if (strcmp(_button, "mouseleft") == 0) {
        ui_mouse_down(engine_ui, (float)p.x, (float)p.y); // at once, as on a computer
    }
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    (void)event;
    UITouch *t = _touch;
    if (!t || ![touches containsObject:t]) {
        return;
    }
    CGPoint p = [t locationInView:self], w = in_window(p);
    CGFloat dx = w.x - _last.x, dy = w.y - _last.y;
    _last = w;
    if (mouse_locked) {
        engine_mouse(GUI_MOUSE_MOVE, dx, dy);
        return;
    }
    if (mouse_wanted) {
        engine_mouse_motion(dx, dy, w.x, w.y);
    }
    if (!_ignored) {
        ui_mouse_move(engine_ui, (float)p.x, (float)p.y);
    }
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    (void)event;
    UITouch *t = _touch;
    if (!t || ![touches containsObject:t]) {
        return;
    }
    _touch = nil;
    CGPoint p = [t locationInView:self];
    engine_key(_button, false);
    if (!engine_proxy.isFirstResponder && !self.isFirstResponder) {
        [self becomeFirstResponder];
    }
    if (_ignored || mouse_locked) {
        return;
    }
    if (!_pointer) {
        ui_mouse_down(engine_ui, (float)_start.x, (float)_start.y);
    }
    ui_mouse_up(engine_ui, (float)p.x, (float)p.y);
    if (!_pointer) {
        ui_mouse_leave(engine_ui);
    }
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    (void)event;
    UITouch *t = _touch;
    if (!t || ![touches containsObject:t]) {
        return;
    }
    _touch = nil;
    engine_key(_button, false);
    ui_cancel_press(engine_ui);
    ui_mouse_leave(engine_ui);
}

- (void)cancelTouch {
    if (_touch) {
        [self touchesCancelled:[NSSet setWithObject:_touch] withEvent:nil];
    }
}

// The pointer of an iPad: hover styles and Go's mouse position follow it.
- (void)hover:(UIHoverGestureRecognizer *)g {
    if (!engine_ui || mouse_locked) {
        return;
    }
    if (g.state == UIGestureRecognizerStateBegan || g.state == UIGestureRecognizerStateChanged) {
        CGPoint p = [g locationInView:self], w = in_window(p);
        if (mouse_wanted) {
            engine_mouse_motion(_hovers ? w.x - _last.x : 0, _hovers ? w.y - _last.y : 0, w.x, w.y);
        }
        _last = w;
        _hovers = true;
        ui_mouse_move(engine_ui, (float)p.x, (float)p.y);
    } else if (g.state == UIGestureRecognizerStateEnded || g.state == UIGestureRecognizerStateCancelled) {
        _hovers = false;
        ui_mouse_leave(engine_ui);
    }
}

- (void)wheel:(UIPanGestureRecognizer *)g {
    if (!engine_ui) {
        return;
    }
    CGPoint t = [g translationInView:self.window]; // the page itself moves
    if (g.state == UIGestureRecognizerStateBegan) {
        _wheel_last = CGPointZero;
    }
    CGFloat dx = _wheel_last.x - t.x, dy = _wheel_last.y - t.y;
    _wheel_last = t;
    if (dx != 0 || dy != 0) {
        engine_mouse(GUI_MOUSE_SCROLL, dx / (engine_ui->font.line_height * 3), dy / (engine_ui->font.line_height * 3));
    }
}

- (BOOL)gestureRecognizer:(UIGestureRecognizer *)g shouldRecognizeSimultaneouslyWithGestureRecognizer:(UIGestureRecognizer *)other {
    (void)other;
    return g == _wheel;
}

// Holding a finger on an input focuses it and offers Paste.
- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)g {
    if (g != _hold) {
        return YES;
    }
    CGPoint p = [g locationInView:self];
    return engine_ui && !mouse_locked && ui_input_at(engine_ui, (float)p.x, (float)p.y);
}

- (void)hold:(UILongPressGestureRecognizer *)g {
    if (g.state != UIGestureRecognizerStateBegan || !engine_ui) {
        return;
    }
    CGPoint p = [g locationInView:self];
    ui_mouse_down(engine_ui, (float)p.x, (float)p.y);
    ui_mouse_up(engine_ui, (float)p.x, (float)p.y);
    if (!engine_proxy.isFirstResponder) {
        return;
    }
    if (ios_at_least(16, 0)) {
        if (!_menu) {
            _menu = [[UIEditMenuInteraction alloc] initWithDelegate:nil];
            [engine_proxy addInteraction:_menu];
        }
        [_menu presentEditMenuWithConfiguration:[UIEditMenuConfiguration configurationWithIdentifier:nil sourcePoint:p]];
    } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [[UIMenuController sharedMenuController] showMenuFromView:engine_proxy rect:CGRectMake(p.x, p.y, 1, 1)];
#pragma clang diagnostic pop
    }
}

// The pointer's shape over each element: a beam over text, none for Cursor none.
- (UIPointerRegion *)pointerInteraction:(UIPointerInteraction *)interaction
                       regionForRequest:(UIPointerRegionRequest *)request
                          defaultRegion:(UIPointerRegion *)region {
    (void)interaction;
    (void)region;
    Cursor cursor = engine_ui ? ui_cursor_at(engine_ui, (float)request.location.x, (float)request.location.y) : CURSOR_AUTO;
    if (mouse_locked) {
        cursor = CURSOR_NONE;
    }
    return [UIPointerRegion regionWithRect:self.bounds identifier:@(cursor)];
}

- (UIPointerStyle *)pointerInteraction:(UIPointerInteraction *)interaction styleForRegion:(UIPointerRegion *)region {
    (void)interaction;
    switch ((Cursor)[(NSNumber *)region.identifier intValue]) {
    case CURSOR_TEXT:
        return [UIPointerStyle styleWithShape:[UIPointerShape beamWithPreferredLength:engine_ui->font.line_height
                                                                                 axis:UIAxisVertical]
                              constrainedAxes:UIAxisNeither];
    case CURSOR_NONE:
        return [UIPointerStyle hiddenPointerStyle];
    default:
        return nil;
    }
}

// Keys from a hardware keyboard. While an input is focused they come from the text proxy, and the
// system only types the ones that are passed on.
- (void)pressesBegan:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
    NSMutableSet *rest = [NSMutableSet set];
    for (UIPress *p in presses) {
        UIKey *key = p.key;
        if (!key || !engine_ui || ui_input_focused(engine_ui)) {
            [rest addObject:p];
            continue;
        }
        if (key.keyCode == UIKeyboardHIDUsageKeyboardEscape) {
            host_mouse_lock(false); // Escape always frees the mouse
        }
        int k = ui_key_for(key.keyCode);
        if (k < 0 || !ui_key(engine_ui, k, (key.modifierFlags & UIKeyModifierShift) != 0)) {
            engine_key(key_name(key), true);
        }
    }
    if (rest.count) {
        [super pressesBegan:rest withEvent:event];
    }
}

- (void)pressesEnded:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
    NSMutableSet *rest = [NSMutableSet set];
    for (UIPress *p in presses) {
        if (p.key) {
            engine_key(key_name(p.key), false);
        }
        if (!p.key || (engine_ui && ui_input_focused(engine_ui))) {
            [rest addObject:p];
        }
    }
    if (rest.count) {
        [super pressesEnded:rest withEvent:event];
    }
}

- (void)pressesCancelled:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
    [self pressesEnded:presses withEvent:event];
}

@end
