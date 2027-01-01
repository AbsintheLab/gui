package gui

/*
#cgo CFLAGS: -I${SRCDIR}/engine/shared/vulkan/include
#cgo windows CPPFLAGS: -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DCOBJMACROS -D_WIN32_WINNT=0x0A00
#cgo windows LDFLAGS: -lgdi32
#cgo linux,!android pkg-config: gtk+-3.0
#cgo linux,!android LDFLAGS: -lm -ldl
#cgo android LDFLAGS: -landroid -llog -ljnigraphics -lm -ldl
#cgo ios CFLAGS: -x objective-c -fobjc-arc
#cgo ios LDFLAGS: -framework UIKit -framework Foundation -framework CoreGraphics -framework CoreText -framework QuartzCore -framework IOSurface -framework WebKit -framework GameController -framework AVFoundation -framework AudioToolbox -framework CoreAudio -framework CoreFoundation

#include <stdlib.h>
#include "types/app.h"
#include "engine/shared/engine.c"

#if defined(__ANDROID__)
#include "engine/android_daemon.c"
#elif defined(__linux__)
#include "engine/linux_daemon.c"
#elif defined(_WIN32)
#include "engine/windows_daemon.c"
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#include "engine/iphone_daemon.m"
#else
#include "engine/darwin_daemon.c"
#endif
#else
#error "SO não suportado"
#endif
*/
import "C"
import (
	"embed"
	"errors"
	"fmt"
	"image"
	"math"
	"reflect"
	"slices"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"
	"unsafe"

	"github.com/AbsintheLab/gui/internal/scene"
	"github.com/AbsintheLab/gui/vulkan"
	"github.com/AbsintheLab/gui/webview"
)

//go:embed engine types
var _ embed.FS

var (
	errInvalidDisplay = errors.New("invalid display value")
	errInvalidCursor  = errors.New("invalid cursor value")
	errInvalidColor   = errors.New("invalid color value")
	errInvalidSize    = errors.New("invalid size value")
)

type App struct {
	children
	c           C.App
	style       Styles
	asyncTasks  []*AsyncFunc
	loop        *loop
	pages       map[string]ComponentFunc
	first       string
	page        string
	history     []string
	mounted     *mounter
	frame       func(dt float64)
	pageRoot    *children   // the shown page's own elements, kept for rebuild
	building    bool        // a page function is running inside mount
	pointerLock bool
	fullscreen  atomic.Bool
}

// Container is where elements are added: the App itself or any Div, Section, etc.
type Container struct {
	nodes []element
	app   *App
}

type element interface {
	mount(e *C.Element, from inherited, m *mounter) error
}

type AsyncFunc struct {
	Ticks    *time.Duration
	AwaitEnd bool
	ExecIn   []time.Time
	fn       func()
}

type Containers struct {
	children
	kind  C.ElementKind
	name  string
	Style Styles
}

type Buttons struct {
	Text  string
	fn    func()
	Style Styles
	mu    sync.Mutex
	shown string
	id    uintptr
}

type Inputs struct {
	Placeholder string
	Style       Styles
	mu          sync.Mutex
	value       string
	queued      bool
	fn          func(value string)
	submit      func(value string)
	shown       string
	id          uintptr
}

type Texts struct {
	Text  string
	Style Styles
	mu    sync.Mutex
	read  func() (string, bool)
	shown string
	id    uintptr
}

type Vulkans struct {
	Style   Styles
	id      uint64
	mu      sync.Mutex
	objects []vulkan.Object
	frame   func(dt float64)
}

var vulkanIDs atomic.Uint64

type WebViews struct {
	Style Styles
	view  *webview.View
	owned bool
}

type Images struct {
	Style   Styles
	picture atomic.Pointer[picture]
}

type Styles struct {
	Display               string
	Width                 float32
	Height                float32
	MinWidth              float32
	MinHeight             float32
	MaxWidth              float32
	MaxHeight             float32
	BackgroundColor       string
	Color                 string
	FontSize              float32 // of the text; it also follows the text size chosen in the system
	FontWeight            int     // 100 to 900: 400 is normal and 700 bold
	BorderSize            float32
	BorderColor           string
	BorderRadiusUpLeft    float32
	BorderRadiusUpRight   float32
	BorderRadiusDownLeft  float32
	BorderRadiusDownRight float32
	PaddingTop            float32
	PaddingRight          float32
	PaddingLeft           float32
	PaddingDown           float32
	MarginTop             float32
	MarginLeft            float32
	MarginRight           float32
	MarginDown            float32
	ZIndex                int
	Cursor                string
	Drag                  bool // dragging it moves the window; buttons and inputs inside keep working
	Hover                 *Styles
	// Mobile is merged over this style while the window is at most MobileWidth pixels wide, so
	// one layout serves a desktop window and a phone screen. Its own Hover applies on top of Hover.
	Mobile *Styles
}

// MobileWidth is the widest window, in logical pixels, that uses Styles.Mobile.
const MobileWidth = 600

// Percent returns a Width, MinWidth or MaxWidth that is p percent of the parent's content width
// (of the window, minus its padding, for top-level elements). It panics unless p is finite and above 0.
func Percent(p float32) float32 {
	if !(p > 0) || !finite(p) {
		panic(fmt.Sprintf("gui: Percent(%v): use a finite number above 0", p))
	}
	return -p
}

// Main

func New() *App {
	a := &App{loop: newLoop()}
	a.app = a
	return a.SetTitle("app").SetSize(400, 400)
}

func (a *App) Do(fn func()) {
	a.loop.post(fn)
}

// View

func (a *App) SetTitle(title string) *App {
	if a.c.title != nil {
		C.free(unsafe.Pointer(a.c.title))
	}
	a.c.title = C.CString(title)
	return a
}

func (a *App) SetStyle(style *Styles) *App {
	if style != nil {
		for _, s := range []*Styles{style, style.Mobile} {
			if s != nil && (s.Width < 0 || s.MinWidth < 0 || s.MaxWidth < 0) {
				panic("gui: SetStyle: the window's size cannot be a Percent")
			}
		}
		a.style.merge(checkStyle("SetStyle", style))
	}
	return a
}

// SetSize panics unless both sides are finite and above 0.
func (a *App) SetSize(width, height float32) *App {
	if !(width > 0 && height > 0) || !finite(width) || !finite(height) {
		panic(fmt.Sprintf("gui: SetSize(%v, %v): width and height must be finite numbers above 0", width, height))
	}
	a.style.Width = width
	a.style.Height = height
	return a
}

func (a *App) SetMaxWidth(width float32) *App {
	a.style.MaxWidth = checkSize("SetMaxWidth", width)
	return a
}

func (a *App) SetMaxHeight(height float32) *App {
	a.style.MaxHeight = checkSize("SetMaxHeight", height)
	return a
}

func (a *App) SetMinWidth(width float32) *App {
	a.style.MinWidth = checkSize("SetMinWidth", width)
	return a
}

func (a *App) SetMinHeight(height float32) *App {
	a.style.MinHeight = checkSize("SetMinHeight", height)
	return a
}

func finite(v float32) bool {
	return v >= -math.MaxFloat32 && v <= math.MaxFloat32
}

// checkSize panics unless v is finite and not negative (0 = automatic).
func checkSize(where string, v float32) float32 {
	if !(v >= 0) || !finite(v) {
		panic(fmt.Sprintf("gui: %s(%v): use a finite number >= 0", where, v))
	}
	return v
}

// checkStyle panics with a clear message if style has an invalid value.
func checkStyle(where string, style *Styles) Styles {
	if style == nil {
		return Styles{}
	}
	var e C.Element
	if err := style.apply(&e, inherited{defaultText, defaultText}, "block"); err != nil {
		panic(fmt.Sprintf("gui: %s: %v", where, err))
	}
	return *style
}

// SetFullscreen makes the window cover its whole monitor, without title bar or taskbar.
// It works before Start and while the window is open; no key leaves it unless the app does.
func (a *App) SetFullscreen(on bool) *App {
	a.fullscreen.Store(on)
	command := C.int32_t(C.GUI_WINDOW_RESTORE)
	if on {
		command = C.GUI_WINDOW_FULLSCREEN
	}
	C.engine_window_command(command)
	return a
}

// Fullscreen reports what the last SetFullscreen asked for.
func (a *App) Fullscreen() bool {
	return a.fullscreen.Load()
}

// SetFrameless removes the title bar and borders the system puts around the window.
// The window still resizes by its edges; give an element Styles{Drag: true} to move it,
// and use Close, Minimize and Maximize for your own buttons. Call it before Start.
func (a *App) SetFrameless(on bool) *App {
	a.c.frameless = C.bool(on)
	return a
}

// SetTransparent lets the desktop show through wherever the window is not opaque, following
// the alpha of the colors: without a BackgroundColor the background is invisible.
// On Linux it needs a desktop with compositing. Call it before Start.
func (a *App) SetTransparent(on bool) *App {
	a.c.transparent = C.bool(on)
	return a
}

// Close closes the window, which makes Start return.
func (a *App) Close() {
	if !startActive.Load() {
		closeEarly.Store(true)
		return
	}
	C.engine_window_command(C.GUI_WINDOW_CLOSE)
}

func (a *App) Minimize() {
	C.engine_window_command(C.GUI_WINDOW_MINIMIZE)
}

// Maximize maximizes the window, or restores it if it already is.
func (a *App) Maximize() {
	C.engine_window_command(C.GUI_WINDOW_MAXIMIZE)
}

// SetFPS caps how often the window redraws continuously (Vulkan views) and sets
// the rate of OnFrame. 0, the default, follows the display (60 for OnFrame). Negative panics.
func (a *App) SetFPS(fps int) *App {
	if fps < 0 {
		panic(fmt.Sprintf("gui: SetFPS(%d): use 0 (automatic) or a positive value", fps))
	}
	a.c.fps = C.int32_t(min(fps, 1000))
	return a
}

// OnFrame runs fn at the app's FPS while the window is open, with the seconds
// since the previous run. It runs on the same goroutine as clicks and Async.
func (a *App) OnFrame(fn func(dt float64)) *App {
	a.frame = fn
	return a
}

// Async

// Async runs fn in the background. Declared inside a Page, it runs only while that page is
// shown and starts over on every visit; outside a page, it runs while the window is open.
func (a *App) Async(fn func()) *AsyncFunc {
	if fn == nil {
		panic("gui: Async(nil): pass a function")
	}
	task := &AsyncFunc{
		fn: fn,
	}
	a.asyncTasks = append(a.asyncTasks, task)
	return task
}

func (af *AsyncFunc) Every(d time.Duration) *AsyncFunc {
	if d <= 0 {
		af.Ticks = nil
		return af
	}
	d = max(d, time.Millisecond)
	af.Ticks = &d
	return af
}

func (af *AsyncFunc) Wait() *AsyncFunc {
	af.AwaitEnd = true
	return af
}

func (af *AsyncFunc) At(times ...time.Time) *AsyncFunc {
	af.ExecIn = append(af.ExecIn, times...)
	return af
}

// Async is App.Async from inside a page or component: the task belongs to the shown page.
func (c *Container) Async(fn func()) *AsyncFunc {
	return c.app.Async(fn)
}

// Do is App.Do from inside a page or component.
func (c *Container) Do(fn func()) {
	c.app.Do(fn)
}

// Containers

// Div adds a block container (full width, one per line by default).
func (c *Container) Div(style *Styles) *Containers {
	return c.container(C.ELEMENT_DIV, "div", style)
}

// Main adds a block container, like Div.
func (c *Container) Main(style *Styles) *Containers {
	return c.container(C.ELEMENT_MAIN, "main", style)
}

// Aside adds a block container, like Div.
func (c *Container) Aside(style *Styles) *Containers {
	return c.container(C.ELEMENT_ASIDE, "aside", style)
}

// Nav adds a block container, like Div.
func (c *Container) Nav(style *Styles) *Containers {
	return c.container(C.ELEMENT_NAV, "nav", style)
}

// Section adds a block container, like Div.
func (c *Container) Section(style *Styles) *Containers {
	return c.container(C.ELEMENT_SECTION, "section", style)
}

// Footer adds a block container, like Div.
func (c *Container) Footer(style *Styles) *Containers {
	return c.container(C.ELEMENT_FOOTER, "footer", style)
}

// add appends e; after the page is mounted it also makes the loop rebuild the window, so
// elements added in a callback show up.
func (c *Container) add(e element) {
	c.nodes = append(c.nodes, e)
	c.changed()
}

func (c *Container) changed() {
	if a := c.app; a != nil && a.mounted != nil && !a.building {
		markStale()
	}
}

// stale is set when the shown elements changed after the mount (only one app runs at a time).
var stale atomic.Bool

// markStale makes the running loop send the elements to the window again after this batch.
func markStale() {
	stale.Store(true)
	kick()
}

// SetStyle replaces the element's style; on screen, it applies when the callback returns.
func (c *Containers) SetStyle(style *Styles) *Containers {
	c.Style = checkStyle(c.name, style)
	if running.Load() != nil {
		markStale()
	}
	return c
}

// SetStyle replaces the element's style; on screen, it applies when the callback returns.
func (b *Buttons) SetStyle(style *Styles) *Buttons {
	b.Style = checkStyle("button", style)
	if running.Load() != nil {
		markStale()
	}
	return b
}

// SetStyle replaces the element's style; on screen, it applies when the callback returns.
func (in *Inputs) SetStyle(style *Styles) *Inputs {
	in.Style = checkStyle("input", style)
	if running.Load() != nil {
		markStale()
	}
	return in
}

// SetStyle replaces the element's style; on screen, it applies when the callback returns.
func (t *Texts) SetStyle(style *Styles) *Texts {
	t.Style = checkStyle("text", style)
	if running.Load() != nil {
		markStale()
	}
	return t
}

// Clear removes every element inside c. To show a list that changes, Clear it and add the
// items again from your data; the window updates after the callback returns.
func (c *Container) Clear() *Container {
	clear(c.nodes)
	c.nodes = c.nodes[:0]
	c.changed()
	return c
}

func (c *Container) container(kind C.ElementKind, name string, style *Styles) *Containers {
	el := &Containers{kind: kind, name: name, Style: checkStyle(name, style)}
	el.app = c.app
	c.add(el)
	return el
}

// Component

// children is the name the package uses inside App and the containers.
type children = Container

// ComponentFunc builds a reusable piece of UI. State declared inside it is
// separate for every call, so each instance keeps its own values.
type ComponentFunc func(c *Container)

func (c *Container) Use(components ...ComponentFunc) *Container {
	for _, component := range components {
		if component != nil {
			component(c)
		}
	}
	return c
}

// Pages

// Page registers a screen. The window opens on "/" or, without it, on the first page registered.
// Elements added straight to the App show on every page, before the page's own elements.
func (a *App) Page(path string, page ComponentFunc) *App {
	if page == nil {
		panic(fmt.Sprintf("gui: Page(%q, nil): pass the page function", path))
	}
	if a.pages == nil {
		a.pages = map[string]ComponentFunc{}
		a.first = path
	}
	a.pages[path] = page
	return a
}

// Navigate rebuilds the window with the page at path. State declared inside the page starts over.
// It returns an error at once, and changes nothing, if no page has that path.
func (a *App) Navigate(path string) error {
	if _, ok := a.pages[path]; !ok {
		return fmt.Errorf("gui: Navigate: no page %q (register it with app.Page)", path)
	}
	a.loop.post(func() { a.show(path, true) })
	return nil
}

// Back returns to the previous page, if there is one.
func (a *App) Back() {
	a.loop.post(func() {
		if len(a.history) == 0 {
			return
		}
		prev := a.history[len(a.history)-1]
		a.history = a.history[:len(a.history)-1]
		a.show(prev, false)
	})
}

// Navigate is App.Navigate from inside a page or component.
func (c *Container) Navigate(path string) error {
	return c.app.Navigate(path)
}

// Back is App.Back from inside a page or component.
func (c *Container) Back() {
	c.app.Back()
}

// Button

// Button adds an inline button; give it a label with SetText and an action with OnClick.
func (c *Container) Button(style *Styles) *Buttons {
	b := &Buttons{Style: checkStyle("button", style)}
	c.add(b)
	return b
}

func (b *Buttons) SetText(text string) *Buttons {
	b.mu.Lock()
	b.Text = text
	b.mu.Unlock()
	kick()
	return b
}

func (b *Buttons) OnClick(fn func()) *Buttons {
	b.fn = fn
	return b
}

// Input

// Input adds an inline one-line text field.
func (c *Container) Input(style *Styles) *Inputs {
	in := &Inputs{Style: checkStyle("input", style)}
	c.add(in)
	return in
}

func (in *Inputs) SetPlaceholder(text string) *Inputs {
	in.Placeholder = text
	return in
}

func (in *Inputs) SetValue(value string) *Inputs {
	in.mu.Lock()
	in.value = value
	in.mu.Unlock()
	kick()
	return in
}

func (in *Inputs) OnChange(fn func(value string)) *Inputs {
	in.mu.Lock()
	in.fn = fn
	in.mu.Unlock()
	return in
}

// OnSubmit runs fn with the text when Enter is pressed in the input. On a phone it is the
// keyboard's Done key, which also closes the keyboard.
func (in *Inputs) OnSubmit(fn func(value string)) *Inputs {
	in.submit = fn
	return in
}

func (in *Inputs) Value() string {
	in.mu.Lock()
	defer in.mu.Unlock()
	return in.value
}

// Vulkan

// Vulkan adds a 3D view rendered with Vulkan. Without a size it is 300x150.
func (c *Container) Vulkan(style *Styles) *Vulkans {
	v := &Vulkans{id: vulkanIDs.Add(1), Style: checkStyle("vulkan", style)}
	c.add(v)
	return v
}

func (v *Vulkans) SetSize(width, height float32) *Vulkans {
	v.Style.Width = checkSize("Vulkan.SetSize", width)
	v.Style.Height = checkSize("Vulkan.SetSize", height)
	return v
}

// OnFrame runs fn after every frame this view draws, with the seconds since the
// previous run. It only runs while the view is on screen, on the same goroutine as clicks.
func (v *Vulkans) OnFrame(fn func(dt float64)) *Vulkans {
	v.frame = fn
	return v
}

// Apply adds a camera, lights and instances (Model.Place) to the view, before Start or
// while it is on screen. A new camera replaces the old one; an instance applied again
// after Remove comes back. Without a camera or light, defaults are used: the camera
// frames every instance and one light shines from above.
func (v *Vulkans) Apply(objects ...vulkan.Object) *Vulkans {
	objects = scene.Compact(objects)
	scene.Restore(objects)
	v.mu.Lock()
	v.objects = scene.Live(v.objects)
	for _, o := range objects {
		if !slices.Contains(v.objects, o) {
			v.objects = append(v.objects, o)
		}
	}
	v.mu.Unlock()

	var s C.Scene
	release := scene.Mount(unsafe.Pointer(&s), objects)
	C.engine_view_apply(C.uint64_t(v.id), &s)
	release()
	return v
}

// WebView

// WebView adds a browser. Without a Height it fills the window below the elements before it
// (never under 150), and without a Width it takes the container's, like a Div. It is a native
// widget above the window's own drawing, so BorderRadius and ZIndex do not apply to it and no
// element can overlap it.
func (c *Container) WebView(style *Styles) *WebViews {
	w := &WebViews{Style: checkStyle("webview", style)}
	c.add(w)
	return w
}

func (w *WebViews) SetSize(width, height float32) *WebViews {
	w.Style.Width = checkSize("WebView.SetSize", width)
	w.Style.Height = checkSize("WebView.SetSize", height)
	return w
}

// Apply shows v in this element. The view keeps its page and state when its element goes away
// with Navigate, so applying it again on the next page continues where it was. A view is shown
// by one element at a time.
func (w *WebViews) Apply(v *webview.View) *WebViews {
	if w.owned {
		w.view.Close()
	}
	w.view, w.owned = v, false
	return w
}

// SetURL loads url in the element's view, creating one that belongs to the element when there
// is none. The element closes a view it created when its page is replaced; a view given to
// Apply is left to whoever made it.
func (w *WebViews) SetURL(url string) *WebViews {
	if w.view == nil {
		w.view, w.owned = webview.New(url, nil), true
		return w
	}
	w.view.SetURL(url)
	return w
}

// Image

// Image adds an inline picture; give it one with SetImage. Without a size it takes the picture's,
// a pixel for each unit, or less if its line has no room. With only a Width or only a Height the
// other follows the picture's shape. With both it covers the box, which cuts what sticks out.
func (c *Container) Image(style *Styles) *Images {
	im := &Images{Style: checkStyle("image", style)}
	c.add(im)
	return im
}

// SetImage shows a copy of img, or nothing for nil. Elements that are given the same img share the
// copy, so a list that is cleared and added again does not copy them again. To show what was drawn
// on img after that, call SetImage again on the same element.
func (im *Images) SetImage(img image.Image) *Images {
	im.picture.Store(newPicture(img, im.picture.Load() != nil))
	if running.Load() != nil {
		markStale()
	}
	return im
}

// Text

// Text adds inline text; it wraps when it is wider than its line.
func (c *Container) Text(style *Styles) *Texts {
	t := &Texts{Style: checkStyle("text", style)}
	c.add(t)
	return t
}

func (t *Texts) SetText(text string) *Texts {
	t.mu.Lock()
	t.Text = text
	t.mu.Unlock()
	kick()
	return t
}

func (t *Texts) Bind(ptr any) *Texts {
	if v := reflect.ValueOf(ptr); v.Kind() == reflect.Pointer && v.IsNil() {
		panic(fmt.Sprintf("gui: Bind got a nil pointer (%T)", ptr))
	}
	switch p := ptr.(type) {
	case *string:
		t.read = watch(p, func(v string) string { return v })
	case *int:
		t.read = watch(p, strconv.Itoa)
	case *int64:
		t.read = watch(p, func(v int64) string { return strconv.FormatInt(v, 10) })
	case *int32:
		t.read = watch(p, func(v int32) string { return strconv.FormatInt(int64(v), 10) })
	case *uint:
		t.read = watch(p, func(v uint) string { return strconv.FormatUint(uint64(v), 10) })
	case *uint64:
		t.read = watch(p, func(v uint64) string { return strconv.FormatUint(v, 10) })
	case *uint32:
		t.read = watch(p, func(v uint32) string { return strconv.FormatUint(uint64(v), 10) })
	case *float64:
		t.read = watch(p, func(v float64) string { return strconv.FormatFloat(v, 'g', -1, 64) })
	case *float32:
		t.read = watch(p, func(v float32) string { return strconv.FormatFloat(float64(v), 'g', -1, 32) })
	case *bool:
		t.read = watch(p, strconv.FormatBool)
	case *int8:
		t.read = watch(p, func(v int8) string { return strconv.FormatInt(int64(v), 10) })
	case *int16:
		t.read = watch(p, func(v int16) string { return strconv.FormatInt(int64(v), 10) })
	case *uint8:
		t.read = watch(p, func(v uint8) string { return strconv.FormatUint(uint64(v), 10) })
	case *uint16:
		t.read = watch(p, func(v uint16) string { return strconv.FormatUint(uint64(v), 10) })
	case *time.Duration:
		t.read = watch(p, time.Duration.String)
	default:
		v := reflect.ValueOf(ptr)
		if v.Kind() != reflect.Pointer || v.IsNil() {
			panic(fmt.Sprintf("gui: Bind needs a pointer, e.g. Bind(&value), got %T", ptr))
		}
		elem := v.Elem()
		if !elem.Type().Implements(stringerType) && !elem.Type().Implements(errorType) {
			switch elem.Kind() {
			case reflect.Int, reflect.Int8, reflect.Int16, reflect.Int32, reflect.Int64:
				t.read = watchKind(elem.Int, func(v int64) string { return strconv.FormatInt(v, 10) })
				return t
			case reflect.Uint, reflect.Uint8, reflect.Uint16, reflect.Uint32, reflect.Uint64:
				t.read = watchKind(elem.Uint, func(v uint64) string { return strconv.FormatUint(v, 10) })
				return t
			case reflect.Float32, reflect.Float64:
				bits := elem.Type().Bits()
				t.read = watchKind(elem.Float, func(v float64) string { return strconv.FormatFloat(v, 'g', -1, bits) })
				return t
			case reflect.Bool:
				t.read = watchKind(elem.Bool, strconv.FormatBool)
				return t
			case reflect.String:
				t.read = watchKind(elem.String, func(v string) string { return v })
				return t
			}
		}
		last, first := "", true
		t.read = func() (string, bool) {
			s := fmt.Sprint(elem.Interface())
			if !first && s == last {
				return "", false
			}
			last, first = s, false
			return s, true
		}
	}
	return t
}

var (
	stringerType = reflect.TypeFor[fmt.Stringer]()
	errorType    = reflect.TypeFor[error]()
)

func watchKind[T comparable](get func() T, format func(T) string) func() (string, bool) {
	var last T
	first := true
	return func() (string, bool) {
		v := get()
		if !first && (v == last || v != v && last != last) {
			return "", false
		}
		last, first = v, false
		return format(v), true
	}
}

func watch[T comparable](p *T, format func(T) string) func() (string, bool) {
	var last T
	first := true
	return func() (string, bool) {
		v := *p
		if !first && (v == last || v != v && last != last) {
			return "", false
		}
		last, first = v, false
		return format(v), true
	}
}

func (t *Texts) current() (string, bool) {
	t.mu.Lock()
	defer t.mu.Unlock()
	s, changed := t.Text, t.Text != t.shown
	if t.read != nil {
		s, changed = t.read()
	}
	if changed {
		t.shown = s
	}
	return s, changed
}

// Style

const defaultColor = "#000000"

func (s *Styles) merge(src Styles) {
	dst := reflect.ValueOf(s).Elem()
	from := reflect.ValueOf(src)
	for i := range from.NumField() {
		if f := from.Field(i); !f.IsZero() {
			dst.Field(i).Set(f)
		}
	}
}

// textStyle is what an element takes from the ones around it when its own style does not say.
type textStyle struct {
	color      string
	fontSize   float32
	fontWeight int
}

// inherited has it for a desktop and for the Mobile styles.
type inherited struct {
	desktop, mobile textStyle
}

var defaultText = textStyle{color: defaultColor}

// inherit returns what the elements inside one with this style take from it.
func (s *Styles) inherit(from inherited) inherited {
	from = inherited{s.text(from.desktop), s.text(from.mobile)}
	if s.Mobile != nil {
		from.mobile = s.Mobile.text(from.mobile)
	}
	return from
}

func (s *Styles) text(from textStyle) textStyle {
	if s.Color != "" {
		from.color = s.Color
	}
	if s.FontSize != 0 {
		from.fontSize = s.FontSize
	}
	if s.FontWeight != 0 {
		from.fontWeight = s.FontWeight
	}
	return from
}

func (s Styles) toC(from textStyle, defaultDisplay string) (C.Style, error) {
	if err := s.checkSizes(); err != nil {
		return C.Style{}, err
	}
	text := s.text(from)
	borderColor := s.BorderColor
	if borderColor == "" {
		borderColor = text.color
	}

	color, err := parseColor("Color", text.color)
	if err != nil {
		return C.Style{}, err
	}
	background, err := parseColor("BackgroundColor", s.BackgroundColor)
	if err != nil {
		return C.Style{}, err
	}
	border, err := parseColor("BorderColor", borderColor)
	if err != nil {
		return C.Style{}, err
	}
	display, err := parseDisplay(s.Display, defaultDisplay)
	if err != nil {
		return C.Style{}, err
	}
	cursor, err := parseCursor(s.Cursor)
	if err != nil {
		return C.Style{}, err
	}

	drag := C.int32_t(0)
	if s.Drag {
		drag = 1
	}

	return C.Style{
		drag:                       drag,
		display:                    display,
		width:                      C.float(s.Width),
		height:                     C.float(s.Height),
		min_width:                  C.float(s.MinWidth),
		min_height:                 C.float(s.MinHeight),
		max_width:                  C.float(s.MaxWidth),
		max_height:                 C.float(s.MaxHeight),
		background_color:           C.uint32_t(background),
		color:                      C.uint32_t(color),
		border_size:                C.float(s.BorderSize),
		border_color:               C.uint32_t(border),
		border_radius_top_left:     C.float(s.BorderRadiusUpLeft),
		border_radius_top_right:    C.float(s.BorderRadiusUpRight),
		border_radius_bottom_left:  C.float(s.BorderRadiusDownLeft),
		border_radius_bottom_right: C.float(s.BorderRadiusDownRight),
		padding_top:                C.float(s.PaddingTop),
		padding_right:              C.float(s.PaddingRight),
		padding_bottom:             C.float(s.PaddingDown),
		padding_left:               C.float(s.PaddingLeft),
		margin_top:                 C.float(s.MarginTop),
		margin_right:               C.float(s.MarginRight),
		margin_bottom:              C.float(s.MarginDown),
		margin_left:                C.float(s.MarginLeft),
		z_index:                    C.int32_t(s.ZIndex),
		cursor:                     cursor,
		font_size:                  C.float(text.fontSize),
		font_weight:                C.int32_t(text.fontWeight),
	}, nil
}

func (s *Styles) apply(e *C.Element, from inherited, defaultDisplay string) error {
	var mobile Styles
	if s.Mobile != nil {
		mobile = *s.Mobile
	}
	hasHover := s.Hover != nil || mobile.Hover != nil
	var err error
	if e.style, e.hover, err = s.withHover(nil, hasHover, from.desktop, defaultDisplay); err != nil {
		return err
	}
	e.has_hover = C.bool(hasHover)
	if s.Mobile == nil && from.mobile == from.desktop {
		return nil
	}
	m := *s
	m.merge(mobile)
	m.Hover = s.Hover
	if e.mobile, e.mobile_hover, err = m.withHover(mobile.Hover, hasHover, from.mobile, defaultDisplay); err != nil {
		return fmt.Errorf("mobile: %w", err)
	}
	e.has_mobile = true
	return nil
}

// withHover converts s and, when hasHover, s with its Hover and then extra merged on top.
func (s Styles) withHover(extra *Styles, hasHover bool, from textStyle, defaultDisplay string) (C.Style, C.Style, error) {
	h := s
	s.Hover, s.Mobile = nil, nil
	style, err := s.toC(from, defaultDisplay)
	if err != nil || !hasHover {
		return style, style, err
	}
	for _, layer := range []*Styles{h.Hover, extra} {
		if layer != nil {
			s.merge(*layer)
		}
	}
	s.Hover, s.Mobile = nil, nil
	hover, err := s.toC(from, defaultDisplay)
	if err != nil {
		return style, style, fmt.Errorf("hover: %w", err)
	}
	return style, hover, nil
}

// checkSizes rejects NaN, infinities and negative sizes; only margins and widths (Percent) may be negative.
func (s *Styles) checkSizes() error {
	if s.FontWeight != 0 && (s.FontWeight < 100 || s.FontWeight > 900) {
		return fmt.Errorf("FontWeight: %w %d (use 100 to 900; 400 is normal and 700 bold)", errInvalidSize, s.FontWeight)
	}
	ok := true
	for _, v := range [...]float32{s.Height, s.MinHeight, s.MaxHeight, s.FontSize,
		s.BorderSize, s.BorderRadiusUpLeft, s.BorderRadiusUpRight, s.BorderRadiusDownLeft, s.BorderRadiusDownRight,
		s.PaddingTop, s.PaddingRight, s.PaddingLeft, s.PaddingDown} {
		ok = ok && v >= 0 && finite(v)
	}
	for _, v := range [...]float32{s.MarginTop, s.MarginLeft, s.MarginRight, s.MarginDown, s.Width, s.MinWidth, s.MaxWidth} {
		ok = ok && finite(v)
	}
	if ok {
		return nil
	}
	v := reflect.ValueOf(*s)
	for i := range v.NumField() {
		f := v.Field(i)
		if f.Kind() != reflect.Float32 {
			continue
		}
		x := float32(f.Float())
		name := v.Type().Field(i).Name
		if !finite(x) || (x < 0 && !strings.HasPrefix(name, "Margin") && !strings.HasSuffix(name, "Width")) {
			if x < 0 {
				return fmt.Errorf("%s: %w %v (use a finite number >= 0; Percent works only for Width, MinWidth and MaxWidth)", name, errInvalidSize, x)
			}
			return fmt.Errorf("%s: %w %v (use a finite number >= 0)", name, errInvalidSize, x)
		}
	}
	return nil
}

func parseDisplay(s, fallback string) (C.Display, error) {
	value := strings.ToLower(strings.TrimSpace(s))
	if value == "" {
		value = fallback
	}
	switch value {
	case "inline":
		return C.DISPLAY_INLINE, nil
	case "block":
		return C.DISPLAY_BLOCK, nil
	case "none":
		return C.DISPLAY_NONE, nil
	}
	return 0, fmt.Errorf("Display: %w %q (use \"inline\", \"block\" or \"none\")", errInvalidDisplay, s)
}

var cursors = map[string]C.Cursor{
	"":            C.CURSOR_AUTO,
	"auto":        C.CURSOR_AUTO,
	"default":     C.CURSOR_DEFAULT,
	"pointer":     C.CURSOR_POINTER,
	"text":        C.CURSOR_TEXT,
	"move":        C.CURSOR_MOVE,
	"not-allowed": C.CURSOR_NOT_ALLOWED,
	"wait":        C.CURSOR_WAIT,
	"progress":    C.CURSOR_PROGRESS,
	"crosshair":   C.CURSOR_CROSSHAIR,
	"help":        C.CURSOR_HELP,
	"ew-resize":   C.CURSOR_EW_RESIZE,
	"ns-resize":   C.CURSOR_NS_RESIZE,
	"nwse-resize": C.CURSOR_NWSE_RESIZE,
	"nesw-resize": C.CURSOR_NESW_RESIZE,
	"none":        C.CURSOR_NONE,
}

func parseCursor(s string) (C.Cursor, error) {
	if c, ok := cursors[strings.ToLower(strings.TrimSpace(s))]; ok {
		return c, nil
	}
	return 0, fmt.Errorf("Cursor: %w %q (use auto, default, pointer, text, move, not-allowed, wait, progress, crosshair, help, ew-resize, ns-resize, nwse-resize, nesw-resize or none)", errInvalidCursor, s)
}

var namedColors = map[string]uint32{
	"black": 0x000000ff, "white": 0xffffffff, "red": 0xff0000ff, "green": 0x008000ff,
	"blue": 0x0000ffff, "yellow": 0xffff00ff, "cyan": 0x00ffffff, "magenta": 0xff00ffff,
	"gray": 0x808080ff, "grey": 0x808080ff, "orange": 0xffa500ff, "purple": 0x800080ff,
}

func parseColor(field, s string) (uint32, error) {
	value := strings.TrimSpace(s)
	if value == "" || strings.EqualFold(value, "transparent") {
		return 0, nil
	}

	if hex, ok := strings.CutPrefix(value, "#"); ok {
		var buf [8]byte
		switch len(hex) {
		case 3, 4:
			for i := 0; i < len(hex); i++ {
				buf[2*i], buf[2*i+1] = hex[i], hex[i]
			}
			hex = string(buf[:2*len(hex)])
		}
		if len(hex) == 6 {
			copy(buf[:], hex)
			buf[6], buf[7] = 'f', 'f'
			hex = string(buf[:])
		}
		if len(hex) == 8 {
			if v, err := strconv.ParseUint(hex, 16, 32); err == nil {
				return uint32(v), nil
			}
		}
	} else if v, ok := namedColors[strings.ToLower(value)]; ok {
		return v, nil
	}

	return 0, fmt.Errorf("%s: %w %q (use #RGB, #RGBA, #RRGGBB, #RRGGBBAA or a basic name such as white)", field, errInvalidColor, s)
}
