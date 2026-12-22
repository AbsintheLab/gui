package com.absinthelab.gui;

import android.content.Intent;
import android.content.MutableContextWrapper;
import android.content.pm.ApplicationInfo;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.SystemClock;
import android.util.Log;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.webkit.CookieManager;
import android.webkit.JavascriptInterface;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebStorage;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import java.io.ByteArrayInputStream;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.concurrent.Executor;

/** One browser: Android's own WebView over the page, driven by engine/android/webview.c. */
final class GuiWeb {
    // Operations and events of types/webview.h.
    private static final int LOAD_URL = 0, LOAD_HTML = 1, RELOAD = 2, BACK = 3, FORWARD = 4, EVAL = 5, ADD_SCRIPT = 6,
        BRIDGE = 7;
    private static final int MESSAGE = 0, URL = 1;
    // The object pages post through; internal/web's bridge script looks for it.
    private static final String PORT = "guiAndroid";

    private static final HashMap<Long, GuiWeb> all = new HashMap<>();

    private final long id;
    private final String profile;
    private final boolean hidden; // private: nothing is kept
    private final String agent;
    private final boolean tools;
    private final String[] allow;
    private final ArrayList<String> scripts = new ArrayList<>();
    private String bridge;
    private final GuiPage.Place place = new GuiPage.Place();
    private MutableContextWrapper context;
    private WebView web;
    private boolean atStart; // scripts run before the page's own, not just as early as possible
    private String shown = ""; // the address last told to Go
    private String url, html;  // what to show; it waits until nothing of an earlier run is left
    private boolean cleared, clearing;
    private long died;         // when the page's process last did

    private GuiWeb(long id, String profile, boolean hidden, String agent, boolean tools, String[] allow) {
        this.id = id;
        this.profile = profile;
        this.hidden = hidden;
        this.agent = agent;
        this.tools = tools;
        this.allow = allow;
    }

    // What C calls

    static boolean create(long id, String url, String html, String[] scripts, String bridge, String profile,
            boolean hidden, String agent, boolean tools, String[] allow) {
        GuiWeb w = new GuiWeb(id, profile, hidden, agent, tools, allow);
        w.bridge = bridge;
        w.scripts.addAll(Arrays.asList(scripts));
        try {
            w.open();
        } catch (RuntimeException e) { // the device has no WebView, or it is being updated
            Log.e("gui", "WebView is not available: " + e);
            return false;
        }
        all.put(id, w);
        if (!html.isEmpty()) {
            w.html(html);
        } else if (!url.isEmpty()) {
            w.load(url);
        }
        return true;
    }

    static void destroy(long id) {
        GuiWeb w = all.remove(id);
        if (w != null) {
            w.close();
        }
    }

    static void place(long id, int x, int y, int width, int height) {
        GuiWeb w = all.get(id);
        if (w == null) {
            return;
        }
        int visibility = width > 0 && height > 0 ? View.VISIBLE : View.INVISIBLE;
        if (visibility != w.web.getVisibility()) {
            w.web.setVisibility(visibility);
            if (visibility == View.INVISIBLE && w.web.hasFocus() && Gui.view != null) {
                Gui.view.page.requestFocus(); // its keyboard goes away with it
            }
        }
        if (visibility == View.VISIBLE && (x != w.place.x || y != w.place.y || width != w.place.width
                || height != w.place.height)) {
            w.place.x = x;
            w.place.y = y;
            w.place.width = width;
            w.place.height = height;
            w.web.setLayoutParams(w.place);
        }
    }

    static void command(long id, int op, String arg) {
        GuiWeb w = all.get(id);
        if (w == null) {
            return;
        }
        switch (op) {
        case LOAD_URL:
            w.load(arg);
            break;
        case LOAD_HTML:
            w.html(arg);
            break;
        case RELOAD:
            w.web.reload();
            break;
        case BACK:
            w.web.goBack();
            break;
        case FORWARD:
            w.web.goForward();
            break;
        case EVAL:
            w.web.evaluateJavascript(arg, null);
            break;
        case ADD_SCRIPT:
            if (!arg.isEmpty() && !w.scripts.contains(arg)) {
                w.scripts.add(arg);
                w.addScript(arg);
            }
            break;
        case BRIDGE:
            if (w.bridge.isEmpty() && !arg.isEmpty()) {
                w.bridge = arg;
                w.addScript(arg);
                w.web.evaluateJavascript(arg, null); // the page already loaded gets window.gui too
            }
            break;
        default:
            break;
        }
    }

    /** A new activity took over: the browsers move to its page as they are. */
    static void adopt(GuiActivity activity, GuiPage page) {
        for (GuiWeb w : all.values()) {
            ViewGroup old = (ViewGroup) w.web.getParent();
            if (old != null) {
                old.removeView(w.web);
            }
            w.context.setBaseContext(activity);
            page.addView(w.web);
        }
    }

    static void pauseAll(boolean pause) {
        for (GuiWeb w : all.values()) {
            if (pause) {
                w.web.onPause();
            } else {
                w.web.onResume();
            }
        }
        if (pause && !all.isEmpty()) {
            CookieManager.getInstance().flush();
        }
    }

    // The browser

    private void open() {
        context = new MutableContextWrapper(Gui.activity != null ? Gui.activity : Gui.app);
        web = new Touchable(context);
        web.setVisibility(View.INVISIBLE); // shown when it is placed
        web.setLayoutParams(place);
        useProfile();

        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setLoadWithOverviewMode(true);
        s.setUseWideViewPort(true);
        s.setBuiltInZoomControls(true);
        s.setDisplayZoomControls(false);
        s.setMediaPlaybackRequiresUserGesture(false);
        // A new window's address loads in this view: shouldOverrideUrlLoading decides like for any link.
        s.setJavaScriptCanOpenWindowsAutomatically(true);
        s.setAllowFileAccess(false);
        if (!agent.isEmpty()) {
            s.setUserAgentString(agent);
        }
        if (tools || (Gui.app.getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0) {
            WebView.setWebContentsDebuggingEnabled(true); // chrome://inspect on a computer; for every view
        }
        web.setWebViewClient(new Client());
        web.setWebChromeClient(new Chrome());

        atStart = has("DOCUMENT_START_SCRIPT");
        listen();
        if (!bridge.isEmpty()) {
            addScript(bridge);
        }
        for (String js : scripts) {
            addScript(js);
        }
        if (Gui.view != null) {
            Gui.view.page.addView(web);
        }
    }

    private void close() {
        ViewGroup parent = (ViewGroup) web.getParent();
        if (parent != null) {
            parent.removeView(web);
        }
        web.stopLoading();
        if (hidden) {
            forget();
        }
        web.destroy();
    }

    private void load(String url) {
        if (Gui.webAllowed(allow, url)) {
            show(url, null);
        }
    }

    private void html(String html) {
        shown = "";
        show(null, html);
    }

    private void show(String url, String html) {
        this.url = url;
        this.html = html;
        if (clearing) {
            return;
        }
        if (html != null) {
            web.loadDataWithBaseURL(null, html, "text/html", "utf-8", null);
        } else if (url != null) {
            web.loadUrl(url);
        }
    }

    private void addScript(String js) {
        if (atStart) {
            support(web, "addDocumentStartJavaScript", js, new String[] { "*" });
        }
    }

    private void message(String data, String origin) {
        // Frames without an origin of their own (SetHTML's page, a sandboxed one) are part of the page.
        boolean ours = origin == null || origin.isEmpty() || origin.equals("null") || Gui.webAllowed(allow, origin);
        if (!bridge.isEmpty() && ours && all.get(id) == this) {
            Gui.webEvent(id, MESSAGE, data);
        }
    }

    /** Sits inside the scroller, so a drag that starts on it scrolls what it shows. */
    private static final class Touchable extends WebView {
        Touchable(android.content.Context context) {
            super(context);
        }

        @SuppressWarnings("deprecation")
        @Override
        public boolean onTouchEvent(MotionEvent e) {
            boolean scrolls = computeVerticalScrollRange() > computeVerticalScrollExtent();
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN && scrolls && getParent() != null) {
                getParent().requestDisallowInterceptTouchEvent(true);
            }
            return super.onTouchEvent(e);
        }
    }

    private final class Client extends WebViewClient {
        // An address outside the allow list does not load; a tap on it opens the system browser, a
        // page that navigates by itself gets nothing.
        @Override
        public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
            Uri uri = request.getUrl();
            String scheme = uri.getScheme() == null ? "" : uri.getScheme().toLowerCase(java.util.Locale.ROOT);
            boolean web = scheme.equals("http") || scheme.equals("https");
            boolean tap = request.hasGesture() && !request.isRedirect();
            if (Arrays.asList("mailto", "tel", "sms", "geo").contains(scheme)) {
                if (tap) {
                    openOutside(uri);
                }
                return true;
            }
            if (Gui.webAllowed(allow, uri.toString())) {
                return false;
            }
            if (web && tap) {
                openOutside(uri);
            }
            return true;
        }

        // The list covers frames too, which never ask shouldOverrideUrlLoading. Runs on another thread.
        @Override
        public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
            String accept = request.getRequestHeaders().get("Accept");
            boolean document = request.isForMainFrame() || accept != null && accept.startsWith("text/html");
            if (allow.length == 0 || !document || Gui.webAllowed(allow, request.getUrl().toString())) {
                return null;
            }
            return new WebResourceResponse("text/plain", "utf-8", new ByteArrayInputStream(new byte[0]));
        }

        // Without document-start scripts (an old WebView), this is as early as they can run.
        @Override
        public void onPageStarted(WebView view, String url, Bitmap icon) {
            if (atStart) {
                return;
            }
            if (!bridge.isEmpty()) {
                view.evaluateJavascript(bridge, null);
            }
            for (String js : scripts) {
                view.evaluateJavascript(js, null);
            }
        }

        @Override
        public void doUpdateVisitedHistory(WebView view, String url, boolean reload) {
            boolean local = url == null || url.startsWith("about:") || url.startsWith("data:");
            if (!local && !url.equals(shown)) {
                shown = url;
                Gui.webEvent(id, URL, url);
            }
        }

        // The page crashed or the system took its memory: load it again instead of closing the app.
        @Override
        public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
            int visibility = web.getVisibility();
            ViewGroup parent = (ViewGroup) web.getParent();
            if (parent != null) {
                parent.removeView(web);
            }
            web.destroy();
            open();
            web.setVisibility(visibility);
            long last = died;
            died = SystemClock.uptimeMillis();
            if (last != 0 && died - last < 10000) {
                Log.e("gui", "WebView: the page keeps ending its process, so it is not loaded again");
            } else if (shown.isEmpty()) {
                show(url, html);
            } else {
                show(shown, null);
            }
            return true;
        }
    }

    private final class Chrome extends WebChromeClient {
        private View full;
        private CustomViewCallback leave;

        @Override
        public boolean onShowFileChooser(WebView view, ValueCallback<Uri[]> callback, FileChooserParams params) {
            return Gui.activity != null && Gui.activity.pickFiles(callback, params);
        }

        // A video in full screen covers the window until it ends.
        @Override
        public void onShowCustomView(View view, CustomViewCallback callback) {
            if (full != null || Gui.activity == null) {
                callback.onCustomViewHidden();
                return;
            }
            full = view;
            leave = callback;
            view.setBackgroundColor(Color.BLACK);
            ((ViewGroup) Gui.activity.getWindow().getDecorView()).addView(view,
                new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }

        @Override
        public void onHideCustomView() {
            if (full != null) {
                ((ViewGroup) full.getParent()).removeView(full);
                leave.onCustomViewHidden();
                full = null;
            }
        }
    }

    private static void openOutside(Uri uri) {
        try {
            Gui.activity.startActivity(new Intent(Intent.ACTION_VIEW, uri).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        } catch (RuntimeException e) {
            Log.w("gui", "nothing opens " + uri);
        }
    }

    // Messages from pages

    /** What pages post through when the WebView is too old to say where a message comes from. */
    private final class Port {
        @JavascriptInterface
        public void postMessage(final String data) {
            Gui.main.post(new Runnable() {
                @Override
                public void run() {
                    if (web != null) {
                        message(data, web.getUrl() != null && web.getUrl().startsWith("http") ? web.getUrl() : null);
                    }
                }
            });
        }
    }

    private void listen() {
        if (!has("WEB_MESSAGE_LISTENER")) {
            web.addJavascriptInterface(new Port(), PORT);
            return;
        }
        InvocationHandler listener = new InvocationHandler() {
            @Override
            public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
                if (method.getName().equals("getSupportedFeatures")) {
                    return new String[] { "WEB_MESSAGE_LISTENER" }; // or the WebView sends it nothing
                }
                if (method.getName().equals("onPostMessage")) { // view, message, origin, main frame, reply
                    Object data = call(args[1], "WebMessageBoundaryInterface", "getData");
                    if (data != null) {
                        message((String) data, args[2] == null ? null : args[2].toString());
                    }
                }
                return null;
            }
        };
        support(web, "addWebMessageListener", PORT, new String[] { "*" }, listener);
    }

    // The WebView's newer features are not in Android's API but in the WebView itself, behind the
    // interfaces the androidx.webkit library uses. This is the little of it that the engine needs.

    private static ClassLoader loader;
    private static Object factory;
    private static List<String> features;

    private static boolean has(String feature) {
        if (features == null) {
            features = new ArrayList<>();
            try {
                if (Build.VERSION.SDK_INT >= 28) {
                    loader = WebView.getWebViewClassLoader();
                } else {
                    Method m = WebView.class.getDeclaredMethod("getFactory");
                    m.setAccessible(true);
                    loader = m.invoke(null).getClass().getClassLoader();
                }
                factory = Class.forName("org.chromium.support_lib_glue.SupportLibReflectionUtil", false, loader)
                    .getDeclaredMethod("createWebViewProviderFactory").invoke(null);
                features.addAll(Arrays.asList((String[]) call(factory, "WebViewProviderFactoryBoundaryInterface",
                    "getSupportedFeatures")));
            } catch (Throwable e) {
                Log.w("gui", "this WebView has none of the newer features: " + e);
            }
        }
        for (String f : features) {
            if (f.equals(feature) || f.startsWith(feature + ":")) {
                return true;
            }
        }
        return false;
    }

    private static Object call(Object target, String type, String name, Object... args) throws Throwable {
        for (Method m : Class.forName("org.chromium.support_lib_boundary." + type, false, loader).getMethods()) {
            if (m.getName().equals(name) && m.getParameterTypes().length == args.length) {
                return ((InvocationHandler) target).invoke(null, m, args);
            }
        }
        throw new NoSuchMethodException(type + "." + name);
    }

    private static Object support(WebView web, String name, Object... args) {
        try {
            Object provider = call(factory, "WebViewProviderFactoryBoundaryInterface", "createWebView", web);
            return call(provider, "WebViewProviderBoundaryInterface", name, args);
        } catch (Throwable e) {
            Log.e("gui", "WebView " + name + ": " + e);
            return null;
        }
    }

    // Profiles. A private view gets one of its own, emptied when it closes. The WebView only deletes
    // profiles this run did not use, so the next run that shows a page does it. It also takes seconds to
    // write down that a profile exists: if the app is killed before, the next new one gets its files.

    private static final String PRIVATE = "gui-private-";
    private static boolean swept;

    private void useProfile() {
        if (profile.isEmpty() && !hidden) {
            return;
        }
        if (!has("MULTI_PROFILE")) {
            Log.w("gui", "this device's WebView has no profiles, so the view uses the default storage");
            return;
        }
        try {
            Object store = call(factory, "WebViewProviderFactoryBoundaryInterface", "getProfileStore");
            if (!swept) {
                swept = true;
                sweep(store);
            }
            String name = hidden ? PRIVATE + id : profile;
            boolean old = ((List<?>) call(store, "ProfileStoreBoundaryInterface", "getAllProfileNames")).contains(name);
            call(store, "ProfileStoreBoundaryInterface", "getOrCreateProfile", name);
            support(web, "setProfile", name);
            if (!cleared && (hidden || !old)) {
                cleared = clearing = true;
                empty(onCleared);
                Gui.main.postDelayed(onCleared, 1000); // if the WebView never says it did
            }
        } catch (Throwable e) {
            clearing = false;
            Log.e("gui", "WebView profile: " + e);
        }
    }

    private final Runnable onCleared = new Runnable() {
        @Override
        public void run() {
            if (clearing) {
                clearing = false;
                if (all.get(id) == GuiWeb.this) {
                    show(url, html);
                }
            }
        }
    };

    private static final Executor onMain = new Executor() {
        @Override
        public void execute(Runnable r) {
            Gui.main.post(r);
        }
    };

    /** Deletes all that sites stored in the view's profile. */
    private void empty(final Runnable then) throws Throwable {
        Object p = support(web, "getProfile");
        WebStorage storage = (WebStorage) call(p, "ProfileBoundaryInterface", "getWebStorage");
        if (has("WEB_STORAGE_DELETE_BROWSING_DATA")) {
            Object converter = call(factory, "WebViewProviderFactoryBoundaryInterface", "getWebkitToCompatConverter");
            Object full = call(converter, "WebkitToCompatConverterBoundaryInterface", "convertWebStorage", storage);
            call(full, "WebStorageBoundaryInterface", "deleteBrowsingData", onMain, then);
            return;
        }
        storage.deleteAllData();
        ((CookieManager) call(p, "ProfileBoundaryInterface", "getCookieManager")).removeAllCookies(
            new ValueCallback<Boolean>() {
                @Override
                public void onReceiveValue(Boolean any) {
                    then.run();
                }
            });
    }

    private static void sweep(Object store) {
        try {
            for (Object name : (List<?>) call(store, "ProfileStoreBoundaryInterface", "getAllProfileNames")) {
                if (((String) name).startsWith(PRIVATE)) {
                    call(store, "ProfileStoreBoundaryInterface", "deleteProfile", name);
                }
            }
        } catch (Throwable e) {
            Log.w("gui", "WebView old profiles: " + e);
        }
    }

    private void forget() {
        web.clearCache(true);
        if (!has("MULTI_PROFILE")) {
            return;
        }
        try {
            empty(onCleared);
        } catch (Throwable e) {
            Log.w("gui", "WebView private storage: " + e);
        }
    }
}
