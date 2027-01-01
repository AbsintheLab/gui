// Apple's MacTypes.h still has QuickDraw's Style and Rect, which the engine's own types are
// named after, so the system headers are all read here with those two renamed.
#define Style MacStyle
#define Rect  MacRect
#import <UIKit/UIKit.h>
#import <WebKit/WebKit.h>
#import <GameController/GameController.h>
#import <QuartzCore/QuartzCore.h>
#import <CoreText/CoreText.h>
#import <CoreVideo/CoreVideo.h>
#import <IOSurface/IOSurfaceObjC.h>
#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#include <CommonCrypto/CommonDigest.h>
#include <os/log.h>
#undef Style
#undef Rect
#include <crt_externs.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "engine/shared/engine.h"

// @available needs Apple's compiler runtime, which clang has on a Mac but not on Linux, so newer
// APIs are guarded by asking the system its version instead.
#pragma clang diagnostic ignored "-Wunguarded-availability"
#pragma clang diagnostic ignored "-Wunguarded-availability-new"
#pragma clang diagnostic ignored "-Wunknown-attributes" // in os_log, unknown to other clangs

static bool ios_at_least(int major, int minor) {
    NSOperatingSystemVersion v = { major, minor, 0 };
    return [[NSProcessInfo processInfo] isOperatingSystemAtLeastVersion:v];
}

// Printing. An app opened from its icon has no terminal: what it prints would be thrown away, so it
// goes to the system's log.

static bool has_terminal(void) {
    struct stat out, null;
    return fstat(STDERR_FILENO, &out) == 0 && stat("/dev/null", &null) == 0 && out.st_rdev != null.st_rdev;
}

void engine_log(const char *line) {
    os_log(OS_LOG_DEFAULT, "%{public}s", line);
}

__attribute__((format(printf, 1, 2)))
static void engine_warn(const char *format, ...) {
    char line[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (has_terminal()) {
        fputs(line, stderr);
        return;
    }
    line[strcspn(line, "\n")] = '\0';
    engine_log(line);
}

#define fprintf(file, ...) engine_warn(__VA_ARGS__)

#include "engine/shared/vulkan/vk.c"
#include "engine/shared/audio/audio.c"
#include "engine/shared/webview/webview.c"
#include "engine/shared/image.c"
#include "engine/ios/ui.h"
#include "engine/ios/webview.m"
#include "engine/ios/async.c"
#include "engine/ios/gamepad.m"
#include "engine/shared/ui/ui.c"
#include "engine/ios/ui.m"
#include "engine/shared/ui/threads.c"
#include "engine/ios/keyboard.m"
#include "engine/ios/page.m"

#define BLINK_PERIOD 0.5
#define BACK_SWIPE   40.0 // how far a swipe from the left edge goes to count

// UIKit runs the app: engine_start gives it the main thread and never gets it back. The process has
// one page, which moves to a new window if iOS lets go of the old one in the background.

@interface GuiController : UIViewController <UIGestureRecognizerDelegate>
@end

static App             *start_app;  // valid while engine_start runs, which is forever
static dispatch_queue_t ui_queue;   // on the main thread; held until the UI exists
static GuiController   *engine_vc;
static uint32_t         window_background; // opaque
static bool             window_fullscreen;

static void main_async(void *data, void (*fn)(void *)) {
    dispatch_async_f(ui_queue, data, fn);
}

// What the UI asks of the window (engine/shared/ui/ui.h)

static void host_layout(void) {
    [engine_scroll change];
}

static void host_redraw(Rect r) {
    [engine_scroll redraw:r];
}

static void host_scroll_to(float y, bool animated) {
    [engine_scroll goTo:y animated:animated];
}

// The keyboard is up exactly while an input is focused. Losing focus hands the hardware keys back
// to the page, unless something else (a browser) already took them.
static void host_input_focus(bool focused) {
    if (!focused) {
        if (engine_proxy.isFirstResponder) {
            [engine_page becomeFirstResponder];
        }
    } else if (engine_proxy.isFirstResponder) {
        [engine_proxy reloadInputViews]; // Return may say something else
    } else {
        [engine_proxy becomeFirstResponder];
    }
}

static void host_input_sync(void) {
    GuiTextProxy *proxy = engine_proxy;
    if (proxy.editing || !proxy.isFirstResponder) {
        return;
    }
    proxy.markedLen = 0;
    [proxy.inputDelegate selectionWillChange:proxy];
    [proxy.inputDelegate textWillChange:proxy];
    [proxy.inputDelegate textDidChange:proxy];
    [proxy.inputDelegate selectionDidChange:proxy];
}

static void host_blink(bool on) {
    static NSTimer *timer;
    [timer invalidate];
    timer = !on ? nil : [NSTimer scheduledTimerWithTimeInterval:BLINK_PERIOD repeats:YES block:^(NSTimer *t) {
        (void)t;
        if (engine_ui) {
            ui_blink(engine_ui);
        }
    }];
}

static void host_animate(bool on) {
    [engine_scroll animate:on];
}

static bool dark(uint32_t c) {
    return 0.2126f * (c >> 24) + 0.7152f * (c >> 16 & 0xFF) + 0.0722f * (c >> 8 & 0xFF) < 128;
}

static void host_background(uint32_t color) {
    window_background = over_white(color);
    uint32_t c = window_background;
    UIColor *shown = [UIColor colorWithRed:(c >> 24) / 255.0 green:(c >> 16 & 0xFF) / 255.0
                                      blue:(c >> 8 & 0xFF) / 255.0 alpha:1];
    engine_vc.view.backgroundColor = engine_scroll.backgroundColor = window_strip.backgroundColor = shown;
    engine_scroll.indicatorStyle = dark(c) ? UIScrollViewIndicatorStyleWhite : UIScrollViewIndicatorStyleBlack;
    [engine_vc setNeedsStatusBarAppearanceUpdate];
}

// iOS apps are always full size and never close or minimize themselves; full screen hides the
// status bar and the home indicator.
static void host_window_command(int32_t command) {
    if (command != GUI_WINDOW_FULLSCREEN && command != GUI_WINDOW_RESTORE) {
        return;
    }
    window_fullscreen = command == GUI_WINDOW_FULLSCREEN;
    [engine_vc setNeedsStatusBarAppearanceUpdate];
    [engine_vc setNeedsUpdateOfHomeIndicatorAutoHidden];
    [engine_vc setNeedsUpdateOfScreenEdgesDeferringSystemGestures];
}

// Mouse lock. On an iPad with a mouse the system hides and holds the pointer while the app is full
// screen, and GCMouse reports its movement. A finger moves like a mouse instead of tapping.

static void mouse_listen(void) {
    for (GCMouse *m in [GCMouse mice]) {
        m.mouseInput.mouseMovedHandler = !mouse_locked ? nil : ^(GCMouseInput *input, float dx, float dy) {
            (void)input;
            if (mouse_locked) {
                engine_mouse(GUI_MOUSE_MOVE, dx, -dy); // GameController's up is positive
            }
        };
    }
}

static void host_mouse_lock(bool lock) {
    if (lock == mouse_locked || (lock && !window_visible)) {
        return;
    }
    mouse_locked = lock;
    mouse_listen();
    if (lock && engine_ui) {
        ui_cancel_press(engine_ui);
        ui_mouse_leave(engine_ui);
    }
    [engine_scroll fit]; // it does not scroll while locked
    [engine_vc setNeedsUpdateOfPrefersPointerLocked];
    engine_mouse(GUI_MOUSE_LOCK, lock, 0);
}

// The window

// What the content stays out of: the safe area, and the buttons of a window on an iPad.
static UIEdgeInsets window_insets(UIView *view) {
    UIEdgeInsets in = view.safeAreaInsets;
    if (view.traitCollection.userInterfaceIdiom == UIUserInterfaceIdiomPad && ios_at_least(26, 0)) {
        UIViewLayoutRegion *clear = [UIViewLayoutRegion safeAreaLayoutRegionWithCornerAdaptation:UIViewLayoutRegionAdaptivityAxisVertical];
        in.top = MAX(in.top, [view edgeInsetsForLayoutRegion:clear].top);
    }
    return in;
}

@implementation GuiController {
    UIScreenEdgePanGestureRecognizer *_back;
}

- (void)loadView {
    UIView *view = [[UIView alloc] initWithFrame:[UIScreen mainScreen].bounds];
    engine_page = [[GuiPage alloc] initWithFrame:view.bounds];
    engine_proxy = [[GuiTextProxy alloc] initWithFrame:view.bounds];
    engine_scroll = [[GuiScroll alloc] initWithFrame:view.bounds];
    window_strip = [UIView new];
    window_strip.hidden = YES;
    [engine_page addSubview:engine_proxy];
    [engine_scroll addSubview:engine_page];
    [view addSubview:engine_scroll];
    [view addSubview:window_strip];

    _back = [[UIScreenEdgePanGestureRecognizer alloc] initWithTarget:self action:@selector(back:)];
    _back.edges = UIRectEdgeLeft;
    _back.delegate = self;
    [view addGestureRecognizer:_back];
    [engine_scroll.panGestureRecognizer requireGestureRecognizerToFail:_back];
    self.view = view;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
    [center addObserver:self selector:@selector(keyboard:) name:UIKeyboardWillChangeFrameNotification object:nil];
    [center addObserver:self selector:@selector(keyboard:) name:UIKeyboardWillHideNotification object:nil];
    [center addObserver:self selector:@selector(font) name:UIContentSizeCategoryDidChangeNotification object:nil];
    [center addObserver:self selector:@selector(font) name:UIAccessibilityBoldTextStatusDidChangeNotification object:nil];
}

- (void)viewSafeAreaInsetsDidChange {
    [super viewSafeAreaInsetsDidChange];
    [self.view setNeedsLayout];
}

- (void)viewWillLayoutSubviews {
    [super viewWillLayoutSubviews];
    CGRect all = self.view.bounds;
    UIEdgeInsets in = window_insets(self.view);
    engine_scroll.frame = all;
    engine_scroll.scrollIndicatorInsets = in;
    window_strip.frame = CGRectMake(0, 0, all.size.width, in.top);
    if (engine_ui && self.view.window) {
        ui_set_insets(engine_ui, (float)in.left, (float)in.top, (float)in.right, (float)in.bottom);
        ui_resize(engine_ui, (float)all.size.width, (float)all.size.height);
    }
}

// The window went to a display with another scale.
- (void)traitCollectionDidChange:(UITraitCollection *)previous {
    [super traitCollectionDidChange:previous];
    float scale = (float)self.traitCollection.displayScale;
    if (engine_ui && self.view.window && scale > 0 && scale != engine_ui->scale) {
        ui_set_font(engine_ui, scale);
    }
}

// People changed the size or weight of the system's text.
- (void)font {
    if (engine_ui) {
        ui_set_font(engine_ui, engine_ui->scale);
    }
}

// The on-screen keyboard covers the bottom of the window; the UI keeps the focused input above it. An
// iPad's floating one covers no edge, and people move it where they want.
- (void)keyboard:(NSNotification *)note {
    if (!engine_ui || !self.view.window) {
        return;
    }
    CGRect all = self.view.bounds;
    CGFloat covered = 0;
    if (![note.name isEqualToString:UIKeyboardWillHideNotification]) {
        CGRect end = [note.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue];
        CGRect hidden = CGRectIntersection(all, [self.view convertRect:end fromCoordinateSpace:self.view.window.screen.coordinateSpace]);
        if (!CGRectIsNull(hidden) && CGRectGetMaxY(hidden) >= CGRectGetMaxY(all)) {
            covered = hidden.size.height;
        }
    }
    [UIView animateWithDuration:[note.userInfo[UIKeyboardAnimationDurationUserInfoKey] doubleValue] animations:^{
        ui_set_keyboard(engine_ui, (float)covered);
        [engine_scroll layoutIfNeeded]; // a page that has to come down does it with the keyboard
    }];
}

// A swipe from the left edge goes back a page, as everywhere on iOS.

- (BOOL)gestureRecognizerShouldBegin:(UIGestureRecognizer *)g {
    return g != _back || (engine_can_back() && !mouse_locked);
}

- (void)back:(UIScreenEdgePanGestureRecognizer *)g {
    if (g.state == UIGestureRecognizerStateEnded && [g translationInView:self.view].x > BACK_SWIPE &&
        [g velocityInView:self.view].x >= 0) {
        engine_back();
    }
}

// The status bar's text is dark on a light page and light on a dark one.
- (UIStatusBarStyle)preferredStatusBarStyle {
    return dark(window_background) ? UIStatusBarStyleLightContent : UIStatusBarStyleDarkContent;
}

- (BOOL)prefersStatusBarHidden {
    return window_fullscreen;
}

- (BOOL)prefersHomeIndicatorAutoHidden {
    return window_fullscreen;
}

// Full screen apps (games) get the first swipe at the screen edges.
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures {
    return window_fullscreen ? UIRectEdgeAll : UIRectEdgeNone;
}

- (BOOL)prefersPointerLocked {
    return mouse_locked;
}

@end

// The window has the user's attention, or lost it to a call, the notifications or another app.
static void window_active(bool active) {
    if (!engine_ui) {
        return;
    }
    ui_window_focus(engine_ui, active);
    engine_gamepad_focus(active);
    if (!active) {
        [engine_page cancelTouch];
        engine_release_keys();
        host_mouse_lock(false);
    }
}

// In the background iOS allows no GPU work, and stops the app soon after.
static void window_shown(bool shown) {
    window_visible = shown;
    [engine_scroll runLink];
    audio_suspend(!shown);
}

@interface GuiSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow *window;
@end

@implementation GuiSceneDelegate

- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
    (void)session;
    (void)options;
    if (start_app->title) {
        scene.title = [NSString stringWithUTF8String:start_app->title];
    }
    engine_vc.view.window.rootViewController = nil; // the window it had
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    self.window.rootViewController = engine_vc;
    [self.window makeKeyAndVisible];
}

- (void)sceneDidDisconnect:(UIScene *)scene {
    (void)scene;
    self.window.rootViewController = nil;
    self.window = nil;
}

- (void)sceneWillEnterForeground:(UIScene *)scene {
    (void)scene;
    window_shown(true);
}

- (void)sceneDidBecomeActive:(UIScene *)scene {
    (void)scene;
    window_active(true);
}

- (void)sceneWillResignActive:(UIScene *)scene {
    (void)scene;
    window_active(false);
}

- (void)sceneDidEnterBackground:(UIScene *)scene {
    (void)scene;
    window_shown(false);
}

@end

static void engine_ended(void) {
    pthread_mutex_lock(&engine_lock);
    engine_running = false;
    pthread_mutex_unlock(&engine_lock);
}

static void engine_launch(void) {
    engine_vc = [GuiController new];
    CGSize size = engine_vc.view.bounds.size;
    engine_ui = ui_create(start_app, (__bridge void *)engine_page, (float)size.width, (float)size.height,
                          (float)[UIScreen mainScreen].scale, engine_async_handler(), engine_change_handler());
    if (!engine_ui) {
        fprintf(stderr, "gui: out of memory for the UI\n");
        engine_ended();
    }
    dispatch_resume(ui_queue);
    if (!engine_ui) {
        return;
    }
    app_async = async_scheduler_start(start_app->async_tasks, start_app->async_tasks_len, engine_async_handler());
    page_async = async_scheduler_start(start_app->page_tasks, start_app->page_tasks_len, engine_async_handler());
    gamepad_start();
    [[NSNotificationCenter defaultCenter] addObserverForName:GCMouseDidConnectNotification object:nil
                                                       queue:[NSOperationQueue mainQueue]
                                                  usingBlock:^(NSNotification *note) {
        (void)note;
        mouse_listen();
    }];
}

@interface GuiAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation GuiAppDelegate

- (BOOL)application:(UIApplication *)application didFinishLaunchingWithOptions:(NSDictionary *)options {
    (void)application;
    (void)options;
    engine_launch();
    return YES;
}

// Only the app's own window gets the page: without a delegate, a second display mirrors it.
- (UISceneConfiguration *)application:(UIApplication *)application
    configurationForConnectingSceneSession:(UISceneSession *)session
                                   options:(UISceneConnectionOptions *)options {
    (void)application;
    (void)options;
    UISceneConfiguration *config = [[UISceneConfiguration alloc] initWithName:nil sessionRole:session.role];
    if ([session.role isEqualToString:UIWindowSceneSessionRoleApplication]) {
        config.delegateClass = [GuiSceneDelegate class];
    }
    return config;
}

- (void)applicationWillTerminate:(UIApplication *)application {
    (void)application;
    engine_ended();
    async_scheduler_stop(app_async);
    async_scheduler_stop(page_async);
    app_async = page_async = NULL;
}

@end

void engine_start(App *app) {
    if (!pthread_main_np()) {
        fprintf(stderr, "gui: on iOS, call Start from main, not from a goroutine\n");
        return;
    }
    start_app = app;
    mouse_wanted = app->pointer_lock;
    window_fullscreen = app->fullscreen;
    window_fps = app->fps;
    ui_queue = dispatch_queue_create_with_target("gui", DISPATCH_QUEUE_SERIAL, dispatch_get_main_queue());
    dispatch_suspend(ui_queue);
    pthread_mutex_lock(&engine_lock);
    engine_running = true; // what Go sends from now on waits for the UI
    pthread_mutex_unlock(&engine_lock);
    @autoreleasepool {
        UIApplicationMain(*_NSGetArgc(), *_NSGetArgv(), nil, NSStringFromClass([GuiAppDelegate class]));
    }
}

// The program

typedef struct {
    const char *files; // where it runs
    const char *zone;
    bool        terminal;
} IOSStart;

// Copies the files packed with the app to where the program runs, once for every version of it. The
// system shares the copies' blocks, so it is fast and takes no space. Backups leave them out, as the
// App Store asks of what the app can make again.
static void copy_files(NSString *from, NSString *to) {
    NSFileManager *files = [NSFileManager defaultManager];
    NSDate *built = [files attributesOfItemAtPath:[NSBundle mainBundle].executablePath error:nil].fileModificationDate;
    NSString *version = [NSString stringWithFormat:@"%@ %f", from, built.timeIntervalSince1970];
    NSString *mark = [to stringByAppendingPathComponent:@".gui-files"];
    if ([version isEqualToString:[NSString stringWithContentsOfFile:mark encoding:NSUTF8StringEncoding error:nil]]) {
        return;
    }
    NSDirectoryEnumerator *all = [files enumeratorAtPath:from];
    for (NSString *name in all) {
        NSString *path = [to stringByAppendingPathComponent:name];
        NSError *error = nil;
        if ([all.fileAttributes.fileType isEqualToString:NSFileTypeDirectory]) {
            [files createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:&error];
        } else {
            [files removeItemAtPath:path error:nil];
            [files copyItemAtPath:[from stringByAppendingPathComponent:name] toPath:path error:&error];
            [[NSURL fileURLWithPath:path] setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
        }
        if (error) {
            fprintf(stderr, "gui: the app's files: %s\n", error.localizedDescription.UTF8String);
            return;
        }
    }
    [version writeToFile:mark atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

IOSStart engine_ios_start(void) {
    @autoreleasepool {
        NSString *home = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
        [[NSFileManager defaultManager] createDirectoryAtPath:home withIntermediateDirectories:YES attributes:nil error:nil];
        copy_files([[NSBundle mainBundle].bundlePath stringByAppendingPathComponent:@"files"], home);
        return (IOSStart){ strdup(home.fileSystemRepresentation), strdup([NSTimeZone localTimeZone].name.UTF8String),
                           has_terminal() };
    }
}
