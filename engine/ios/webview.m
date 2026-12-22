#import <UIKit/UIKit.h>
#import <WebKit/WebKit.h>
#include <CommonCrypto/CommonDigest.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engine/shared/engine.h"
#include "engine/shared/webview/webview.h"

// WKWebView, the system's own browser. Every view is a subview of the page (GuiPage), placed at the
// points of its element's content box, so it scrolls with it.

static bool wv_debug(void) {
    static int on = -1;
    if (on < 0) {
        on = getenv("GUI_WEBVIEW_DEBUG") != NULL;
    }
    return on > 0;
}

static char *wv_dup(const char *s) {
    if (!s || !s[0]) {
        return NULL;
    }
    size_t n = strlen(s) + 1;
    char *copy = malloc(n);
    if (copy) {
        memcpy(copy, s, n);
    }
    return copy;
}

static bool wv_push(char ***list, size_t *len, const char *s) {
    char *copy = wv_dup(s);
    char **grown = copy ? realloc(*list, (*len + 1) * sizeof(**list)) : NULL;
    if (!grown) {
        free(copy);
        return false;
    }
    *list = grown;
    grown[(*len)++] = copy;
    return true;
}

static void wv_free_list(char **list, size_t len) {
    for (size_t i = 0; i < len; i++) {
        free(list[i]);
    }
    free(list);
}

static NSString *wv_string(const char *s) {
    NSString *str = s ? [NSString stringWithUTF8String:s] : nil;
    return str ? str : @"";
}

static NSURL *wv_url(const char *s) {
    NSString *str = wv_string(s);
    NSURL *url = [NSURL URLWithString:str];
    if (!url) { // spaces and other characters a pasted address may have
        NSMutableCharacterSet *ok = [[NSCharacterSet URLQueryAllowedCharacterSet] mutableCopy];
        [ok addCharactersInString:@"#%"];
        url = [NSURL URLWithString:[str stringByAddingPercentEncodingWithAllowedCharacters:ok]];
    }
    return url;
}

// Storage. Views of the same (profile, private) share one data store, which shares cookies and
// local storage between them.

typedef struct {
    char *profile;
    bool  private_mode;
    void *store; // WKWebsiteDataStore, retained
} WvStore;

static WvStore *wv_stores;
static size_t   wv_stores_len;

// A profile is kept under a UUID made from its name, so the same name finds the same storage.
static NSUUID *wv_profile_uuid(const char *profile) API_AVAILABLE(ios(17.0)) {
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(profile, (CC_LONG)strlen(profile), digest);
    digest[6] = (digest[6] & 0x0F) | 0x50;
    digest[8] = (digest[8] & 0x3F) | 0x80;
    return [[NSUUID alloc] initWithUUIDBytes:digest];
}

static WKWebsiteDataStore *wv_store_new(const char *profile, bool private_mode) {
    if (private_mode) {
        return [WKWebsiteDataStore nonPersistentDataStore];
    }
    if (profile[0]) {
        if (ios_at_least(17, 0)) {
            return [WKWebsiteDataStore dataStoreForIdentifier:wv_profile_uuid(profile)];
        }
        fprintf(stderr, "gui: WebView profiles need iOS 17, so this view uses the default storage\n");
    }
    return [WKWebsiteDataStore defaultDataStore];
}

static WKWebsiteDataStore *wv_store_for(const char *profile, bool private_mode) {
    const char *name = profile ? profile : "";
    for (size_t i = 0; i < wv_stores_len; i++) {
        if (wv_stores[i].private_mode == private_mode && strcmp(wv_stores[i].profile, name) == 0) {
            return (__bridge WKWebsiteDataStore *)wv_stores[i].store;
        }
    }
    WKWebsiteDataStore *store = wv_store_new(name, private_mode);
    size_t n = strlen(name) + 1;
    char *copy = malloc(n);
    WvStore *grown = copy ? realloc(wv_stores, (wv_stores_len + 1) * sizeof(*grown)) : NULL;
    if (!grown) {
        free(copy);
        return store;
    }
    memcpy(copy, name, n);
    wv_stores = grown;
    wv_stores[wv_stores_len++] = (WvStore){ copy, private_mode, (void *)CFBridgingRetain(store) };
    return store;
}

struct Browser {
    uint64_t id;
    void    *view;     // WKWebView, retained
    void    *delegate; // GuiWebDelegate, retained
    void    *html;     // the last HTML it was given, NSString, retained
    char    *bridge;
    char   **scripts;
    size_t   scripts_len;
    char   **allow;
    size_t   allow_len;
    bool     shown;
};

// Links for other apps, which no browser loads.
static bool wv_is_app_link(NSURL *url) {
    NSString *scheme = url.scheme.lowercaseString;
    return scheme && [@[ @"mailto", @"tel", @"sms", @"facetime", @"maps" ] containsObject:scheme];
}

static void wv_open_external(NSURL *url) {
    if (wv_debug()) {
        fprintf(stderr, "gui: webview: opening in the system browser: %s\n", url.absoluteString.UTF8String);
    }
    [[UIApplication sharedApplication] openURL:url options:@{} completionHandler:nil];
}

static bool wv_allowed(const Browser *b, NSURL *url) {
    const char *uri = url.absoluteString.UTF8String;
    return uri && web_allowed((const char *const *)b->allow, b->allow_len, uri);
}

static WKWebView *wv_view(const Browser *b) {
    return (__bridge WKWebView *)b->view;
}

static void wv_load_html(Browser *b, NSString *html) {
    if (b->html) {
        CFRelease(b->html);
    }
    b->html = (void *)CFBridgingRetain(html);
    [wv_view(b) loadHTMLString:html baseURL:nil];
}

static NSString *wv_escape(NSString *s) {
    s = [s stringByReplacingOccurrencesOfString:@"&" withString:@"&amp;"];
    return [s stringByReplacingOccurrencesOfString:@"<" withString:@"&lt;"];
}

// What a page waits for after alert, confirm or prompt. WebKit wants exactly one answer, so a dialog
// that goes away without any, or could not open, is cancelled.
@interface GuiWebAnswer : NSObject
@property(nonatomic, copy) void (^give)(NSString *text); // nil for Cancel
@end

@implementation GuiWebAnswer

- (void)is:(NSString *)text {
    void (^give)(NSString *) = self.give;
    self.give = nil;
    if (give) {
        give(text);
    }
}

- (void)dealloc {
    [self is:nil];
}

@end

// The delegate and message handler of one view. WebKit keeps message handlers strongly, so the
// view's id stands in for the Browser, which may be gone when a late callback arrives.
@interface GuiWebDelegate : NSObject <WKNavigationDelegate, WKUIDelegate, WKScriptMessageHandler>
@property(nonatomic) uint64_t viewID;
@property(nonatomic) double   died; // when the page's process last did
@end

@implementation GuiWebDelegate

// An address outside the allow list does not load; a tap on it hands it to the system browser,
// a page that navigates by itself gets nothing. The list covers frames too.
- (void)webView:(WKWebView *)webView
    decidePolicyForNavigationAction:(WKNavigationAction *)action
                    decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler {
    (void)webView;
    Browser *b = web_find(self.viewID);
    NSURL *url = action.request.URL;
    bool app = wv_is_app_link(url);
    bool allowed = !app && (!b || wv_allowed(b, url));
    bool user = action.navigationType == WKNavigationTypeLinkActivated;
    if (wv_debug()) {
        fprintf(stderr, "gui: webview: navigation to %s (allowed: %d, user initiated: %d)\n",
                url.absoluteString.UTF8String, (int)allowed, (int)user);
    }
    if (allowed) {
        decisionHandler(WKNavigationActionPolicyAllow);
        return;
    }
    decisionHandler(WKNavigationActionPolicyCancel);
    if (user && (app || web_is_http(url.absoluteString.UTF8String))) {
        wv_open_external(url);
    }
}

// A page asked for a new window (window.open, target=_blank). It never gets one: an allowed http(s)
// address loads in this view, a tap on another host's address goes to the system browser, and
// anything else is dropped.
- (WKWebView *)webView:(WKWebView *)webView
    createWebViewWithConfiguration:(WKWebViewConfiguration *)configuration
               forNavigationAction:(WKNavigationAction *)action
                    windowFeatures:(WKWindowFeatures *)features {
    (void)configuration;
    (void)features;
    Browser *b = web_find(self.viewID);
    NSURL *url = action.request.URL;
    const char *uri = url.absoluteString.UTF8String;
    if (!b || !uri) {
        return nil;
    }
    bool allowed = wv_allowed(b, url);
    bool user = action.navigationType == WKNavigationTypeLinkActivated || action.targetFrame == nil;
    if (allowed && web_is_http(uri)) {
        // Loads on the next turn of the loop, not from inside the request for a window.
        dispatch_async(dispatch_get_main_queue(), ^{
            if (web_find(self.viewID)) {
                [webView loadRequest:[NSURLRequest requestWithURL:url]];
            }
        });
    } else if (user && (wv_is_app_link(url) || (!allowed && web_is_http(uri)))) {
        wv_open_external(url);
    }
    return nil;
}

// iOS ends the process of a page to get memory back, which leaves the view white.
- (void)webViewWebContentProcessDidTerminate:(WKWebView *)webView {
    double last = self.died;
    self.died = CACurrentMediaTime();
    if (last > 0 && self.died - last < 10) {
        fprintf(stderr, "gui: the page keeps ending its process, so it is not loaded again\n");
        return;
    }
    Browser *b = web_find(self.viewID);
    bool local = !webView.URL || [webView.URL.scheme isEqualToString:@"about"];
    if (b && b->html && local) {
        [webView loadHTMLString:(__bridge NSString *)b->html baseURL:nil];
    } else {
        [webView reload];
    }
}

// An address that does not load leaves the view as it was, so it is told why, as the other systems'
// browsers do.
- (void)webView:(WKWebView *)webView didFailProvisionalNavigation:(WKNavigation *)navigation withError:(NSError *)error {
    (void)navigation;
    NSURL *url = error.userInfo[NSURLErrorFailingURLErrorKey];
    if (!url || ![error.domain isEqualToString:NSURLErrorDomain] || error.code == NSURLErrorCancelled ||
        error.code == NSURLErrorUnsupportedURL) { // a link for some app
        return;
    }
    NSString *page = [NSString stringWithFormat:
        @"<meta name=viewport content='width=device-width'><meta name=color-scheme content='light dark'>"
        @"<body style='font:-apple-system-body;text-align:center;padding:25vh 24px'>%@<p>"
        @"<button style='font:inherit' onclick='location.reload()'>&#x21bb;</button>",
        wv_escape(error.localizedDescription)];
    [webView loadSimulatedRequest:[NSURLRequest requestWithURL:url] responseHTMLString:page];
}

// alert, confirm and prompt: WebKit leaves the dialogs to the app. text is prompt's.
- (void)ask:(NSString *)message of:(WKFrameInfo *)frame in:(WKWebView *)webView cancel:(bool)cancel
       text:(NSString *)text answer:(void (^)(NSString *text))give {
    GuiWebAnswer *answer = [GuiWebAnswer new];
    answer.give = give;
    NSString *host = frame.request.URL.host;
    UIAlertController *alert = [UIAlertController alertControllerWithTitle:host.length ? host : nil message:message
                                                            preferredStyle:UIAlertControllerStyleAlert];
    if (text) {
        [alert addTextFieldWithConfigurationHandler:^(UITextField *field) {
            field.text = text;
        }];
    }
    NSBundle *words = [NSBundle bundleForClass:[UIApplication class]]; // in the user's language
    if (cancel) {
        [alert addAction:[UIAlertAction actionWithTitle:[words localizedStringForKey:@"Cancel" value:nil table:nil]
                                                  style:UIAlertActionStyleCancel handler:^(UIAlertAction *action) {
            (void)action;
            [answer is:nil];
        }]];
    }
    __weak UIAlertController *shown = alert;
    [alert addAction:[UIAlertAction actionWithTitle:[words localizedStringForKey:@"OK" value:nil table:nil]
                                              style:UIAlertActionStyleDefault handler:^(UIAlertAction *action) {
        (void)action;
        NSString *typed = shown.textFields.firstObject.text;
        [answer is:typed ? typed : @""];
    }]];
    UIViewController *top = webView.window.rootViewController;
    while (top.presentedViewController && !top.presentedViewController.beingDismissed) {
        top = top.presentedViewController;
    }
    [top presentViewController:alert animated:YES completion:nil];
}

- (void)webView:(WKWebView *)webView runJavaScriptAlertPanelWithMessage:(NSString *)message
    initiatedByFrame:(WKFrameInfo *)frame completionHandler:(void (^)(void))done {
    [self ask:message of:frame in:webView cancel:false text:nil answer:^(NSString *text) {
        (void)text;
        done();
    }];
}

- (void)webView:(WKWebView *)webView runJavaScriptConfirmPanelWithMessage:(NSString *)message
    initiatedByFrame:(WKFrameInfo *)frame completionHandler:(void (^)(BOOL))done {
    [self ask:message of:frame in:webView cancel:true text:nil answer:^(NSString *text) {
        done(text != nil);
    }];
}

- (void)webView:(WKWebView *)webView runJavaScriptTextInputPanelWithPrompt:(NSString *)prompt
    defaultText:(NSString *)text initiatedByFrame:(WKFrameInfo *)frame completionHandler:(void (^)(NSString *))done {
    [self ask:prompt of:frame in:webView cancel:true text:text ? text : @"" answer:done];
}

// A page called window.gui.send. Only a view with a bridge listens: that is what puts window.gui
// in pages in the first place.
- (void)userContentController:(WKUserContentController *)controller didReceiveScriptMessage:(WKScriptMessage *)message {
    (void)controller;
    Browser *b = web_find(self.viewID);
    if (!b || !b->bridge) {
        return;
    }
    NSString *text = nil;
    if ([message.body isKindOfClass:[NSString class]]) {
        text = message.body;
    } else if ([NSJSONSerialization isValidJSONObject:message.body]) {
        NSData *json = [NSJSONSerialization dataWithJSONObject:message.body options:0 error:nil];
        text = json ? [[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding] : nil;
    } else {
        text = [message.body description];
    }
    if (text) {
        engine_web_event(self.viewID, WEB_EVENT_MESSAGE, text.UTF8String);
    }
}

// The address changed. Local pages (SetHTML shows about:blank) are not reported.
- (void)observeValueForKeyPath:(NSString *)keyPath ofObject:(id)object change:(NSDictionary *)change context:(void *)context {
    (void)keyPath;
    (void)change;
    (void)context;
    const char *uri = ((WKWebView *)object).URL.absoluteString.UTF8String;
    if (uri && strncmp(uri, "data:", 5) != 0 && strncmp(uri, "about:", 6) != 0) {
        engine_web_event(self.viewID, WEB_EVENT_URL, uri);
    }
}

@end

static void wv_add_script(Browser *b, const char *js) {
    WKUserScript *script = [[WKUserScript alloc] initWithSource:wv_string(js)
                                                  injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                                               forMainFrameOnly:NO];
    [wv_view(b).configuration.userContentController addUserScript:script];
}

static bool wv_has_script(const Browser *b, const char *js) {
    for (size_t i = 0; i < b->scripts_len; i++) {
        if (strcmp(b->scripts[i], js) == 0) {
            return true;
        }
    }
    return false;
}

static void wv_eval(Browser *b, const char *js) {
    [wv_view(b) evaluateJavaScript:wv_string(js) completionHandler:nil];
}

static void wv_load_url(Browser *b, const char *url) {
    NSURL *u = wv_url(url);
    if (u) {
        [wv_view(b) loadRequest:[NSURLRequest requestWithURL:u]];
    }
}

static void wv_free_browser(Browser *b) {
    if (b->html) {
        CFRelease(b->html);
    }
    free(b->bridge);
    wv_free_list(b->scripts, b->scripts_len);
    wv_free_list(b->allow, b->allow_len);
    free(b);
}

Browser *browser_create(const WebView *spec, void *parent) {
    UIView *page = (__bridge UIView *)parent;
    Browser *b = calloc(1, sizeof(*b));
    if (!b) {
        return NULL;
    }
    b->id = spec->view_id;
    b->bridge = wv_dup(spec->bridge);
    for (size_t i = 0; i < spec->scripts_len; i++) {
        wv_push(&b->scripts, &b->scripts_len, spec->scripts[i]);
    }
    for (size_t i = 0; i < spec->allow_len; i++) {
        wv_push(&b->allow, &b->allow_len, spec->allow[i]);
    }

    GuiWebDelegate *delegate = [GuiWebDelegate new];
    delegate.viewID = b->id;

    WKWebViewConfiguration *config = [WKWebViewConfiguration new];
    config.websiteDataStore = wv_store_for(spec->profile, spec->private_mode);
    config.allowsInlineMediaPlayback = YES;
    config.preferences.javaScriptCanOpenWindowsAutomatically = YES; // window.open reaches the delegate
    // Registered for every view; messages are only heard once the view has a bridge.
    [config.userContentController addScriptMessageHandler:delegate name:@"gui"];

    WKWebView *view = [[WKWebView alloc] initWithFrame:CGRectZero configuration:config];
    view.navigationDelegate = delegate;
    view.UIDelegate = delegate;
    view.hidden = YES; // shown when it is placed
    // The engine already keeps the view out of the notch and the home indicator.
    view.scrollView.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
    if (spec->user_agent && spec->user_agent[0]) {
        view.customUserAgent = wv_string(spec->user_agent);
    }
    if (ios_at_least(16, 4)) {
        view.inspectable = spec->dev_tools; // Safari's Develop menu on a Mac
    }
    [view addObserver:delegate forKeyPath:@"URL" options:NSKeyValueObservingOptionNew context:NULL];
    b->view = (void *)CFBridgingRetain(view);
    b->delegate = (void *)CFBridgingRetain(delegate);

    if (b->bridge) {
        wv_add_script(b, b->bridge);
    }
    for (size_t i = 0; i < b->scripts_len; i++) {
        wv_add_script(b, b->scripts[i]);
    }
    [page addSubview:view];

    // The HTML wins over the address, as it does in the element: an empty string is nothing.
    if (spec->html && spec->html[0]) {
        wv_load_html(b, wv_string(spec->html));
    } else if (spec->url && spec->url[0]) {
        wv_load_url(b, spec->url);
    }
    return b;
}

void browser_destroy(Browser *b) {
    WKWebView *view = CFBridgingRelease(b->view);
    GuiWebDelegate *delegate = CFBridgingRelease(b->delegate);
    [view removeObserver:delegate forKeyPath:@"URL"];
    [view stopLoading];
    view.navigationDelegate = nil;
    view.UIDelegate = nil;
    [view.configuration.userContentController removeScriptMessageHandlerForName:@"gui"];
    [view removeFromSuperview];
    wv_free_browser(b);
}

void browser_place(Browser *b, int x, int y, int width, int height) {
    WKWebView *view = wv_view(b);
    if (width <= 0 || height <= 0) {
        if (b->shown) {
            [view resignFirstResponder]; // the keyboard goes away with it
            view.hidden = YES;
            b->shown = false;
        }
        return;
    }
    CGRect frame = CGRectMake(x, y, width, height);
    if (!CGRectEqualToRect(view.frame, frame)) {
        view.frame = frame;
    }
    if (!b->shown) {
        view.hidden = NO;
        b->shown = true;
    }
}

// A browser is a subview of the page, so there is nothing to tell it when the window moves.
void browser_parent_moved(Browser *b) {
    (void)b;
}

void browser_command(Browser *b, int32_t op, const char *arg) {
    WKWebView *view = wv_view(b);
    switch (op) {
    case WEB_LOAD_URL:
        if (arg[0]) {
            wv_load_url(b, arg);
        }
        break;
    case WEB_LOAD_HTML:
        wv_load_html(b, wv_string(arg));
        break;
    case WEB_RELOAD:
        [view reload];
        break;
    case WEB_BACK:
        [view goBack];
        break;
    case WEB_FORWARD:
        [view goForward];
        break;
    case WEB_EVAL:
        wv_eval(b, arg);
        break;
    case WEB_ADD_SCRIPT:
        if (arg[0] && !wv_has_script(b, arg) && wv_push(&b->scripts, &b->scripts_len, arg)) {
            wv_add_script(b, arg);
        }
        break;
    case WEB_BRIDGE:
        if (arg[0] && !b->bridge) {
            b->bridge = wv_dup(arg);
            if (b->bridge) {
                wv_add_script(b, arg);
                wv_eval(b, arg); // the page already loaded gets window.gui too
            }
        }
        break;
    }
}

void browser_backend_shutdown(void) {
    for (size_t i = 0; i < wv_stores_len; i++) {
        free(wv_stores[i].profile);
        CFRelease(wv_stores[i].store);
    }
    free(wv_stores);
    wv_stores = NULL;
    wv_stores_len = 0;
}
