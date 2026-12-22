// Package web holds the browser views behind the public gui/webview package.
// It reaches the engine only through OnCommand, which the gui package sets, and
// receives what the engine reports through Handle.
package web

import (
	"encoding/json"
	"slices"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
)

// Operations OnCommand sends to the engine. arg is the URL, HTML or script the name says;
// OpBridge carries the script that wires window.gui into pages.
const (
	OpLoadURL int32 = iota
	OpLoadHTML
	OpReload
	OpBack
	OpForward
	OpEval
	OpAddScript
	OpBridge
	OpClose
)

// Events the engine reports through Handle: a message a page sent, the URL it moved to, and
// that the native browser now exists (data is the version of the state it was created from).
const (
	EventMessage int32 = iota
	EventURL
	EventCreated
)

// OnCommand tells the running engine to act on the native view with this id. It runs with the
// view locked, which keeps commands in the order the state changed, so it must neither block
// nor call View methods. The engine drops commands for a view whose native browser does not
// exist yet; Handle repairs that when the browser is created. The gui package sets it.
var OnCommand func(id uint64, op int32, arg string)

var viewIDs atomic.Uint64

var registry = struct {
	sync.Mutex
	views map[uint64]*View
}{views: map[uint64]*View{}}

const bridgeScript = `(function () {
	if (window.gui) return;
	var post = function () {};
	if (window.chrome && window.chrome.webview) {
		post = function (m) { window.chrome.webview.postMessage(m); };
	} else if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.gui) {
		post = function (m) { window.webkit.messageHandlers.gui.postMessage(m); };
	} else if (window.guiAndroid) {
		post = function (m) { window.guiAndroid.postMessage(m); };
	}
	window.gui = {
		send: function (m) { post(typeof m === "string" ? m : JSON.stringify(m)); },
		onmessage: null,
		recv: function (m) { if (typeof this.onmessage === "function") this.onmessage(m); }
	};
})();`

// Options are fixed when the native view is created; New copies them.
type Options struct {
	// Profile names the storage (cookies, local storage, cache) the view uses.
	// Views with the same name share it; empty is the app's default.
	Profile string
	// Private keeps cookies and storage out of the profile: nothing is saved between runs.
	Private bool
	// UserAgent replaces the engine's own.
	UserAgent string
	// DevTools lets the user open the developer tools.
	DevTools bool
	// Allow lists the hosts that may load inside the view, as "exemplo.com" or
	// "*.exemplo.com" (subdomains only). It governs every navigation, SetURL and frames
	// included: an address of another host does not load, and its pages cannot send messages.
	// A click on such a link opens it in the system browser; a page that navigates on its own
	// just stays where it was. New windows (window.open, target="_blank") never open: an
	// allowed http(s) address loads in the view itself. Empty allows every host.
	Allow []string
}

// View is a page in a browser that lives apart from the element showing it, like a Camera
// does from the Vulkan view: it survives Navigate and can be shown by one WebView at a time.
// Its methods work before Start and while the window is open, from any goroutine. The native
// browser is only created when the view first goes on screen, with what was set until then.
type View struct {
	id         uint64
	opts       Options
	mu         sync.Mutex
	version    uint64
	url        string
	html       string
	scripts    []string
	bridged    bool
	onMessage  func(msg string)
	onNavigate func(url string)
	closed     bool
}

// New creates a view that loads url when it first goes on screen. A url without a scheme gets
// https:// (http:// for localhost). A nil opts uses the defaults. Close the view when it is no
// longer needed.
func New(url string, opts *Options) *View {
	v := &View{id: viewIDs.Add(1), url: normalizeURL(url)}
	if opts != nil {
		v.opts = *opts
		v.opts.Allow = slices.Clone(opts.Allow)
	}
	registry.Lock()
	registry.views[v.id] = v
	registry.Unlock()
	return v
}

// normalizeURL turns what a person types into an address: "exemplo.com/a" becomes
// "https://exemplo.com/a", and localhost stays on plain http.
func normalizeURL(s string) string {
	s = strings.TrimSpace(s)
	if s == "" || strings.Contains(s, "://") {
		return s
	}
	lower := strings.ToLower(s)
	for _, scheme := range []string{"about:", "data:", "file:", "blob:", "mailto:", "tel:"} {
		if strings.HasPrefix(lower, scheme) {
			return s
		}
	}
	host := lower
	if i := strings.IndexAny(host, "/?#"); i >= 0 {
		host = host[:i]
	}
	if i := strings.LastIndex(host, ":"); i >= 0 && !strings.HasSuffix(host, "]") {
		host = host[:i]
	}
	switch host {
	case "localhost", "127.0.0.1", "[::1]":
		return "http://" + s
	}
	return "https://" + s
}

// SetURL loads url in the view; see New for how it is completed.
func (v *View) SetURL(url string) *View {
	url = normalizeURL(url)
	v.mu.Lock()
	v.url, v.html = url, ""
	v.version++
	v.send(OpLoadURL, url)
	v.mu.Unlock()
	return v
}

// SetHTML loads html as the page.
func (v *View) SetHTML(html string) *View {
	v.mu.Lock()
	v.url, v.html = "", html
	v.version++
	v.send(OpLoadHTML, html)
	v.mu.Unlock()
	return v
}

func (v *View) Reload() {
	v.command(OpReload, "")
}

func (v *View) Back() {
	v.command(OpBack, "")
}

func (v *View) Forward() {
	v.command(OpForward, "")
}

// Eval runs js in the current page. It does nothing until the view has been on screen once:
// use AddScript for code every page needs.
func (v *View) Eval(js string) {
	v.command(OpEval, js)
}

// AddScript runs js at the start of every page the view loads, before the page's own scripts.
func (v *View) AddScript(js string) *View {
	v.mu.Lock()
	v.scripts = append(v.scripts, js)
	v.version++
	v.send(OpAddScript, js)
	v.mu.Unlock()
	return v
}

// OnMessage receives what pages send with window.gui.send(msg); objects arrive as JSON.
// Without it pages get no window.gui. Pages of hosts outside Options.Allow cannot send (an
// empty Allow permits every host, so only give it to a view that loads trusted pages). fn
// runs on the same goroutine as clicks. Passing nil stops the delivery; pages that already
// have window.gui keep it until they reload.
func (v *View) OnMessage(fn func(msg string)) *View {
	v.mu.Lock()
	v.onMessage = fn
	if fn != nil && !v.bridged {
		v.bridged = true
		v.version++
		v.send(OpBridge, bridgeScript)
	}
	v.mu.Unlock()
	return v
}

// OnNavigate is told the address the view moved to, after the page started loading. It runs
// on the same goroutine as clicks, and pages shown with SetHTML are not reported.
func (v *View) OnNavigate(fn func(url string)) *View {
	v.mu.Lock()
	v.onNavigate = fn
	v.mu.Unlock()
	return v
}

// Send hands msg to window.gui.onmessage in the current page. Prefer it to building JS for
// Eval: msg is escaped, so it can never run as code.
func (v *View) Send(msg string) {
	quoted, _ := json.Marshal(msg)
	v.command(OpEval, "window.gui&&window.gui.recv("+string(quoted)+")")
}

// URL is the address the view is on, as the last navigation reported it.
func (v *View) URL() string {
	v.mu.Lock()
	defer v.mu.Unlock()
	return v.url
}

// Close destroys the native browser. A closed view cannot be shown again.
func (v *View) Close() {
	v.mu.Lock()
	if v.closed {
		v.mu.Unlock()
		return
	}
	v.send(OpClose, "")
	v.closed = true
	v.mu.Unlock()

	registry.Lock()
	delete(registry.views, v.id)
	registry.Unlock()
}

func (v *View) command(op int32, arg string) {
	v.mu.Lock()
	v.send(op, arg)
	v.mu.Unlock()
}

// send runs with v.mu held.
func (v *View) send(op int32, arg string) {
	if OnCommand != nil && !v.closed {
		OnCommand(v.id, op, arg)
	}
}

// replay brings a native view that was created from older state up to date. Every command it
// sends is absolute, or ignored when repeated, so it is safe even if the view already had it.
func (v *View) replay() {
	if v.bridged {
		v.send(OpBridge, bridgeScript)
	}
	for _, js := range v.scripts {
		v.send(OpAddScript, js)
	}
	switch {
	case v.html != "":
		v.send(OpLoadHTML, v.html)
	case v.url != "":
		v.send(OpLoadURL, v.url)
	}
}

// Spec is what the engine needs to create the native view. Version identifies the state it
// was taken from, and comes back with EventCreated.
type Spec struct {
	ID      uint64
	Version uint64
	URL     string
	HTML    string
	Scripts []string
	Bridge  string
	Options Options
}

// Mount returns the state to create the native view with, or false if the view was closed.
// Bridge is the script that wires window.gui, empty until OnMessage is set.
func Mount(v *View) (Spec, bool) {
	v.mu.Lock()
	defer v.mu.Unlock()
	if v.closed {
		return Spec{}, false
	}
	s := Spec{
		ID:      v.id,
		Version: v.version,
		URL:     v.url,
		HTML:    v.html,
		Scripts: slices.Clone(v.scripts),
		Options: v.opts,
	}
	if v.bridged {
		s.Bridge = bridgeScript
	}
	return s, true
}

// Handle delivers an engine event to the view with this id. The gui package calls it on
// the loop goroutine, so callbacks run where clicks do.
func Handle(id uint64, kind int32, data string) {
	registry.Lock()
	v := registry.views[id]
	registry.Unlock()
	if v == nil {
		return
	}
	switch kind {
	case EventMessage:
		v.mu.Lock()
		fn := v.onMessage
		v.mu.Unlock()
		if fn != nil {
			fn(data)
		}
	case EventURL:
		v.mu.Lock()
		v.url, v.html = data, ""
		fn := v.onNavigate
		v.mu.Unlock()
		if fn != nil {
			fn(data)
		}
	case EventCreated:
		built, err := strconv.ParseUint(data, 10, 64)
		v.mu.Lock()
		if err != nil || built != v.version {
			v.replay()
		}
		v.mu.Unlock()
	}
}
