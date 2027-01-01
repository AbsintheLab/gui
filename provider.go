package gui

/*
#include <stdlib.h>
#include "types/app.h"

extern void guiInvoke(uintptr_t fn_id);
extern void guiInputChanged(uintptr_t fn_id, char *value);
extern void guiKey(char *key, bool down);
extern void guiMouse(int32_t kind, double x, double y);
extern void guiMotion(double dx, double dy, double x, double y);
extern void guiWebEvent(uint64_t view_id, int32_t kind, char *data);
extern void guiGamepad(int32_t index, GamepadState *state);
extern void guiGamepadFocus(bool focused);
extern void guiBack(void);
*/
import "C"
import (
	"errors"
	"fmt"
	"os"
	"runtime"
	"slices"
	"sync/atomic"
	"time"
	"unsafe"

	"github.com/AbsintheLab/gui/internal/scene"
	"github.com/AbsintheLab/gui/internal/sound"
	"github.com/AbsintheLab/gui/internal/web"
	"github.com/AbsintheLab/gui/webview"
)

var startActive, closeEarly atomic.Bool

func (a *App) Start() {
	if !startActive.CompareAndSwap(false, true) {
		panic("gui: Start is already running")
	}
	defer func() { closeEarly.Store(false); startActive.Store(false) }()
	if closeEarly.Swap(false) {
		return
	}
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()

	style, err := a.style.toC(defaultText, "block")
	if err != nil {
		panic(fmt.Sprintf("gui: app: %v", err))
	}
	a.c.style = style
	if a.style.Mobile != nil {
		m := a.style
		m.merge(*a.style.Mobile)
		m.Mobile = nil
		if a.c.mobile, err = m.toC(defaultText, "block"); err != nil {
			panic(fmt.Sprintf("gui: app: mobile: %v", err))
		}
		a.c.has_mobile = true
	}

	if a.page == "" && len(a.pages) > 0 {
		a.page = a.first
		if _, ok := a.pages["/"]; ok {
			a.page = "/"
		}
	}
	page, err := a.mount()
	if err != nil {
		panic("gui: " + err.Error())
	}
	a.mounted = page
	a.c.children, a.c.children_len = page.root, page.rootLen
	a.c.page_tasks, a.c.page_tasks_len = page.tasks, page.tasksLen

	// Async declared outside a page lives as long as the window.
	life := &mounter{}
	a.c.async_tasks, a.c.async_tasks_len = life.asyncTasks(a.asyncTasks, nil)

	if a.loop == nil {
		a.loop = newLoop()
	}
	a.loop.texts, a.loop.buttons, a.loop.inputs = page.texts, page.buttons, page.inputs
	a.loop.rebuild, a.loop.back = a.rebuild, a.Back
	a.loop.stop, a.loop.done = make(chan struct{}), make(chan struct{}) // closed by an earlier Start
	running.Store(a.loop)
	go a.loop.run()
	if a.frame != nil {
		go a.frames(&frameFunc{fn: a.frame}, a.loop.stop)
	}
	defer func() {
		running.CompareAndSwap(a.loop, nil)
		close(a.loop.stop)
		<-a.loop.done // show may still be swapping pages
		a.c.children, a.c.children_len = nil, 0
		a.c.page_tasks, a.c.page_tasks_len = nil, 0
		a.c.async_tasks, a.c.async_tasks_len = nil, 0
		a.mounted.free()
		a.mounted.closeUnused(nil)
		life.free()
	}()

	C.engine_set_async_handler(C.AsyncHandler(C.guiInvoke))
	C.engine_set_change_handler(C.ChangeHandler(C.guiInputChanged))
	resetKeys()
	C.engine_set_key_handler(C.KeyHandler(C.guiKey))
	resetMouse()
	a.c.pointer_lock = C.bool(a.pointerLock)
	a.c.fullscreen = C.bool(a.fullscreen.Load())
	C.engine_set_mouse_handler(C.MouseHandler(C.guiMouse))
	C.engine_set_motion_handler(C.MotionHandler(C.guiMotion))
	C.engine_set_web_handler(C.WebHandler(C.guiWebEvent))
	resetGamepads()
	C.engine_set_gamepad_handlers(C.GamepadHandler(C.guiGamepad), C.GamepadFocusHandler(C.guiGamepadFocus))
	setBackable(len(a.history) > 0)
	C.engine_start(&a.c)
}

// setBackable tells the engine whether the phone's back button has a page to return to.
func setBackable(on bool) {
	if on {
		C.engine_set_back_handler(C.BackHandler(C.guiBack))
	} else {
		C.engine_set_back_handler(nil)
	}
}

func init() {
	var s C.Scene
	var m C.ModelData
	mine := []uintptr{
		unsafe.Sizeof(s), unsafe.Offsetof(s.lights), unsafe.Offsetof(s.instances_len), unsafe.Sizeof(C.SceneInstance{}),
		unsafe.Sizeof(m), unsafe.Offsetof(m.nodes), unsafe.Offsetof(m.bounds_max),
		unsafe.Sizeof(C.SceneCamera{}), unsafe.Sizeof(C.SceneLight{}), unsafe.Sizeof(C.ModelNode{}),
		unsafe.Sizeof(C.ModelChannel{}), unsafe.Sizeof(C.ModelAnimation{}),
		unsafe.Sizeof(C.ModelDraw{}), unsafe.Sizeof(C.ModelTexture{}),
	}
	if !slices.Equal(mine, scene.Layout()) {
		panic("gui: internal/scene was built with old C headers (stale Go cache); run `go clean -cache` and build again")
	}
	scene.OnInstance = func(id uint64, op int32, position [3]float32, animation int32) {
		p := [3]C.float{C.float(position[0]), C.float(position[1]), C.float(position[2])}
		C.engine_instance(C.uint64_t(id), C.int32_t(op), &p[0], C.int32_t(animation))
	}
	scene.OnCamera = func(id uint64, camera unsafe.Pointer) {
		C.engine_set_camera(C.uint64_t(id), (*C.SceneCamera)(camera))
	}

	if C.WEB_LOAD_URL != web.OpLoadURL || C.WEB_LOAD_HTML != web.OpLoadHTML || C.WEB_RELOAD != web.OpReload ||
		C.WEB_BACK != web.OpBack || C.WEB_FORWARD != web.OpForward || C.WEB_EVAL != web.OpEval ||
		C.WEB_ADD_SCRIPT != web.OpAddScript || C.WEB_BRIDGE != web.OpBridge || C.WEB_CLOSE != web.OpClose ||
		C.WEB_EVENT_MESSAGE != web.EventMessage || C.WEB_EVENT_URL != web.EventURL ||
		C.WEB_EVENT_CREATED != web.EventCreated {
		panic("gui: internal/web does not match the webview C headers; run `go clean -cache` and build again")
	}
	if C.AUDIO_PLAY != sound.OpPlay || C.AUDIO_RESUME != sound.OpResume || C.AUDIO_PAUSE != sound.OpPause ||
		C.AUDIO_STOP != sound.OpStop || C.AUDIO_LOOP != sound.OpLoop || C.AUDIO_VOLUME != sound.OpVolume ||
		C.AUDIO_CLOSE != sound.OpClose {
		panic("gui: internal/sound does not match the audio C headers; run `go clean -cache` and build again")
	}
	sound.OnLoad = func(id uint64, path string, stream bool) error {
		var msg *C.char
		if !C.engine_audio_load(C.uint64_t(id), (*C.char)(unsafe.Pointer(unsafe.StringData(path))), C.size_t(len(path)), C.bool(stream), &msg) {
			return errors.New(C.GoString(msg))
		}
		return nil
	}
	sound.OnCommand = func(id uint64, op int32, value float32) {
		C.engine_audio(C.uint64_t(id), C.int32_t(op), C.float(value))
	}
	sound.OnPlaying = func(id uint64) bool {
		return bool(C.engine_audio_playing(C.uint64_t(id)))
	}
	web.OnCommand = func(id uint64, op int32, arg string) {
		C.engine_web(C.uint64_t(id), C.int32_t(op), (*C.char)(unsafe.Pointer(unsafe.StringData(arg))), C.size_t(len(arg)))
	}
}

// frames runs the app's OnFrame at its FPS (60 by default) until the window closes.
func (a *App) frames(f *frameFunc, stop <-chan struct{}) {
	fps := int(a.c.fps)
	if fps <= 0 {
		fps = 60
	}
	t := time.NewTicker(time.Second / time.Duration(fps))
	defer t.Stop()
	for {
		select {
		case <-t.C:
			f.tick(a.loop)
		case <-stop:
			return
		}
	}
}

// mount builds the C tree for the app's own elements followed by the current page, and the
// page's Async tasks, which run only while this mount is the shown one.
func (a *App) mount() (*mounter, error) {
	nodes := a.nodes
	var tasks []*AsyncFunc
	if page := a.pages[a.page]; page != nil {
		c := &children{app: a}
		n := len(a.asyncTasks)
		a.building = true
		page(c)
		a.building = false
		a.pageRoot = c
		tasks = slices.Clone(a.asyncTasks[n:])
		clear(a.asyncTasks[n:])
		a.asyncTasks = a.asyncTasks[:n]
		nodes = append(slices.Clip(nodes), c.nodes...)
	}
	m := &mounter{}
	var err error
	if m.root, m.rootLen, err = m.children(nodes, a.style.inherit(inherited{defaultText, defaultText})); err != nil {
		m.free()
		return nil, err
	}
	m.pageTasks = &mounter{}
	m.tasks, m.tasksLen = m.pageTasks.asyncTasks(tasks, a)
	return m, nil
}

// rebuild sends the current elements to the window again when some were added or cleared after the
// mount. Unlike show, it keeps the page's state, Async tasks, scroll and focus.
func (a *App) rebuild() {
	if !stale.Swap(false) || a.mounted == nil {
		return
	}
	nodes := a.nodes
	if a.pageRoot != nil {
		nodes = append(slices.Clip(nodes), a.pageRoot.nodes...)
	}
	m := &mounter{}
	var err error
	if m.root, m.rootLen, err = m.children(nodes, a.style.inherit(inherited{defaultText, defaultText})); err != nil {
		m.free()
		fmt.Fprintf(os.Stderr, "gui: adding elements: %v\n", err)
		return
	}
	if !C.engine_update_root(m.root, m.rootLen) {
		m.closeUnused(a.mounted)
		m.free()
		return
	}
	m.tasks, m.tasksLen = a.mounted.tasks, a.mounted.tasksLen
	m.pageTasks, a.mounted.pageTasks = a.mounted.pageTasks, nil
	a.mounted.free()
	a.mounted.closeUnused(m)
	a.mounted = m
	a.loop.texts, a.loop.buttons, a.loop.inputs = m.texts, m.buttons, m.inputs
}

// show swaps the window to the page at path. It runs on the loop goroutine.
func (a *App) show(path string, push bool) {
	prev := a.page
	a.page = path
	m, err := a.mount()
	if err != nil {
		a.page = prev
		fmt.Fprintf(os.Stderr, "gui: Navigate %q: %v\n", path, err)
		return
	}
	setBackable(len(a.history) > 0 || push && prev != path)
	if !C.engine_set_root(m.root, m.rootLen, m.tasks, m.tasksLen) {
		a.page = prev
		m.closeUnused(a.mounted)
		m.free()
		return
	}
	if push && prev != path {
		a.history = append(a.history, prev)
	}
	// The engine copied what it needs, so the old page's C memory and callbacks can go.
	a.mounted.free()
	a.mounted.closeUnused(m)
	a.mounted = m
	a.loop.texts, a.loop.buttons, a.loop.inputs = m.texts, m.buttons, m.inputs
}

type mounter struct {
	release   []func()
	count     uintptr
	texts     []*Texts
	buttons   []*Buttons
	inputs    []*Inputs
	owned     []*web.View
	pin       runtime.Pinner // the pictures that the window may be drawing
	root      *C.Element
	rootLen   C.size_t
	pageTasks *mounter             // owns the page's Async tasks, which outlive a rebuild
	styles    map[styleKey]cStyles // styles already converted in this mount
	blocks    []unsafe.Pointer     // C memory holding this mount's strings
	arena     []byte               // what is left of the last block
	tasks     *C.AsyncFunc
	tasksLen  C.size_t
}

func (m *mounter) free() {
	for _, release := range slices.Backward(m.release) {
		release()
	}
	m.release = nil
	for _, b := range m.blocks {
		C.free(b)
	}
	m.blocks, m.arena = nil, nil
	m.pin.Unpin()
	if m.pageTasks != nil {
		m.pageTasks.free()
		m.pageTasks = nil
	}
}

// closeUnused closes the browsers this page's elements created for themselves, except those the
// page in keep still shows.
func (m *mounter) closeUnused(keep *mounter) {
	for _, v := range m.owned {
		if keep == nil || !slices.Contains(keep.owned, v) {
			v.Close()
		}
	}
	m.owned = nil
}

func (m *mounter) strings(list []string) (**C.char, C.size_t) {
	if len(list) == 0 {
		return nil, 0
	}
	arr := (**C.char)(C.calloc(C.size_t(len(list)), C.size_t(unsafe.Sizeof((*C.char)(nil)))))
	m.release = append(m.release, func() { C.free(unsafe.Pointer(arr)) })
	out := unsafe.Slice(arr, len(list))
	for i, s := range list {
		out[i] = m.cstring(s)
	}
	return arr, C.size_t(len(list))
}

const arenaBlock = 64 << 10

// cstring copies s into C memory that lives until free. Short strings share blocks, so a
// page costs a few C allocations instead of one per string.
func (m *mounter) cstring(s string) *C.char {
	s = clean(s)
	n := len(s) + 1
	if n > arenaBlock/4 {
		p := C.CString(s)
		m.release = append(m.release, func() { C.free(unsafe.Pointer(p)) })
		return p
	}
	if len(m.arena) < n {
		b := C.malloc(arenaBlock)
		if b == nil {
			panic("gui: out of memory")
		}
		m.blocks = append(m.blocks, b)
		m.arena = unsafe.Slice((*byte)(b), arenaBlock)
	}
	copy(m.arena, s)
	m.arena[len(s)] = 0
	p := (*C.char)(unsafe.Pointer(&m.arena[0]))
	m.arena = m.arena[n:]
	return p
}

// styleKey is a style as converted: equal keys give equal C styles within one mount.
type styleKey struct {
	style   Styles
	from    inherited
	display string
}

type cStyles struct {
	style, hover, mobile, mobileHover C.Style
	hasHover, hasMobile               C.bool
}

// apply is Styles.apply with a cache, since many elements of a page share a style.
func (m *mounter) apply(s *Styles, e *C.Element, from inherited, display string) error {
	key := styleKey{*s, from, display}
	if c, ok := m.styles[key]; ok {
		e.style, e.hover, e.mobile, e.mobile_hover = c.style, c.hover, c.mobile, c.mobileHover
		e.has_hover, e.has_mobile = c.hasHover, c.hasMobile
		return nil
	}
	if err := s.apply(e, from, display); err != nil {
		return err
	}
	if m.styles == nil {
		m.styles = map[styleKey]cStyles{}
	}
	m.styles[key] = cStyles{e.style, e.hover, e.mobile, e.mobile_hover, e.has_hover, e.has_mobile}
	return nil
}

func (m *mounter) callback(fn func()) C.uintptr_t {
	id := registerCallback(fn)
	if id != 0 {
		m.release = append(m.release, func() { unregisterCallback(id) })
	}
	return id
}

func (m *mounter) register(v any) C.uintptr_t {
	id := register(v)
	m.release = append(m.release, func() { unregisterCallback(id) })
	return id
}

func (m *mounter) children(nodes []element, from inherited) (*C.Element, C.size_t, error) {
	if len(nodes) == 0 {
		return nil, 0, nil
	}
	arr := (*C.Element)(C.calloc(C.size_t(len(nodes)), C.size_t(unsafe.Sizeof(C.Element{}))))
	m.release = append(m.release, func() { C.free(unsafe.Pointer(arr)) })
	elements := unsafe.Slice(arr, len(nodes))
	for i, n := range nodes {
		m.count++
		if err := n.mount(&elements[i], from, m); err != nil {
			return nil, 0, err
		}
	}
	return arr, C.size_t(len(nodes)), nil
}

// asyncTasks builds the C list of tasks. With an app, they are a page's: a run already queued
// when the app shows another mount is skipped.
func (m *mounter) asyncTasks(tasks []*AsyncFunc, a *App) (*C.AsyncFunc, C.size_t) {
	if len(tasks) == 0 {
		return nil, 0
	}
	arr := (*C.AsyncFunc)(C.calloc(C.size_t(len(tasks)), C.size_t(unsafe.Sizeof(C.AsyncFunc{}))))
	m.release = append(m.release, func() { C.free(unsafe.Pointer(arr)) })
	out := unsafe.Slice(arr, len(tasks))
	for i, t := range tasks {
		fn := t.fn
		if a != nil {
			fn = func() {
				if a.mounted != nil && a.mounted.pageTasks == m {
					t.fn()
				}
			}
		}
		if t.AwaitEnd && t.fn != nil {
			out[i].fn_id = m.register(awaitFunc(fn))
		} else if t.Ticks != nil && t.fn != nil {
			out[i].fn_id = m.register(newTickFunc(fn))
		} else {
			out[i].fn_id = m.callback(fn)
		}
		if t.AwaitEnd {
			out[i].await_end = true
		}
		if t.Ticks != nil {
			out[i].ticks_ns = C.int64_t(*t.Ticks)
		}
		if len(t.ExecIn) == 0 {
			continue
		}
		times := (*C.int64_t)(C.calloc(C.size_t(len(t.ExecIn)), C.size_t(unsafe.Sizeof(C.int64_t(0)))))
		m.release = append(m.release, func() { C.free(unsafe.Pointer(times)) })
		for j, at := range t.ExecIn {
			unsafe.Slice(times, len(t.ExecIn))[j] = C.int64_t(at.UnixNano())
		}
		out[i].exec_in_ns, out[i].exec_in_len = times, C.size_t(len(t.ExecIn))
	}
	return arr, C.size_t(len(tasks))
}

func (c *Containers) mount(e *C.Element, from inherited, m *mounter) error {
	if err := m.apply(&c.Style, e, from, "block"); err != nil {
		return fmt.Errorf("%s: %w", c.name, err)
	}
	e.kind = c.kind
	var err error
	e.children, e.children_len, err = m.children(c.nodes, c.Style.inherit(from))
	return err
}

func (b *Buttons) mount(e *C.Element, from inherited, m *mounter) error {
	if err := m.apply(&b.Style, e, from, "inline"); err != nil {
		return fmt.Errorf("button %q: %w", b.Text, err)
	}
	e.kind = C.ELEMENT_BUTTON
	b.mu.Lock()
	text := b.Text
	b.shown, b.id = text, m.count-1
	b.mu.Unlock()
	m.buttons = append(m.buttons, b)
	e.button.text = m.cstring(text)
	e.button.on_click = m.callback(b.fn)
	return nil
}

func (in *Inputs) mount(e *C.Element, from inherited, m *mounter) error {
	if err := m.apply(&in.Style, e, from, "inline"); err != nil {
		return fmt.Errorf("input %q: %w", in.Placeholder, err)
	}
	e.kind = C.ELEMENT_INPUT
	in.mu.Lock()
	value := in.value
	in.shown, in.id = value, m.count-1
	in.mu.Unlock()
	m.inputs = append(m.inputs, in)
	e.input.value = m.cstring(value)
	e.input.placeholder = m.cstring(in.Placeholder)
	e.input.on_change = m.register(in)
	if submit := in.submit; submit != nil {
		e.input.on_submit = m.callback(func() { submit(in.Value()) })
	}
	return nil
}

func (v *Vulkans) mount(e *C.Element, from inherited, m *mounter) error {
	if err := m.apply(&v.Style, e, from, "inline"); err != nil {
		return fmt.Errorf("vulkan: %w", err)
	}
	e.kind = C.ELEMENT_VULKAN
	v.mu.Lock()
	objects := slices.Clone(v.objects)
	v.mu.Unlock()
	m.release = append(m.release, scene.Mount(unsafe.Pointer(&e.scene), objects))
	e.scene.view_id = C.uint64_t(v.id)
	if v.frame != nil {
		e.scene.on_frame = m.register(&frameFunc{fn: v.frame})
	}
	return nil
}

func (w *WebViews) mount(e *C.Element, from inherited, m *mounter) error {
	if err := m.apply(&w.Style, e, from, "block"); err != nil {
		return fmt.Errorf("webview: %w", err)
	}
	e.kind = C.ELEMENT_WEBVIEW
	if w.view == nil {
		return nil
	}
	spec, ok := web.Mount(w.view)
	if !ok {
		if !w.owned {
			return nil
		}
		// Closed with the window of an earlier Start.
		w.view = webview.New(w.view.URL(), nil)
		spec, _ = web.Mount(w.view)
	}
	if w.owned {
		m.owned = append(m.owned, w.view)
	}
	e.webview.view_id = C.uint64_t(spec.ID)
	e.webview.version = C.uint64_t(spec.Version)
	e.webview.url = m.cstring(spec.URL)
	e.webview.html = m.cstring(spec.HTML)
	e.webview.scripts, e.webview.scripts_len = m.strings(spec.Scripts)
	e.webview.bridge = m.cstring(spec.Bridge)
	e.webview.profile = m.cstring(spec.Options.Profile)
	e.webview.private_mode = C.bool(spec.Options.Private)
	e.webview.user_agent = m.cstring(spec.Options.UserAgent)
	e.webview.dev_tools = C.bool(spec.Options.DevTools)
	e.webview.allow, e.webview.allow_len = m.strings(spec.Options.Allow)
	return nil
}

func (im *Images) mount(e *C.Element, from inherited, m *mounter) error {
	if err := m.apply(&im.Style, e, from, "inline"); err != nil {
		return fmt.Errorf("image: %w", err)
	}
	e.kind = C.ELEMENT_IMAGE
	if p := im.picture.Load(); p != nil {
		e.image = p.mount(m)
	}
	return nil
}

func (t *Texts) mount(e *C.Element, from inherited, m *mounter) error {
	if err := m.apply(&t.Style, e, from, "inline"); err != nil {
		return fmt.Errorf("text %q: %w", t.Text, err)
	}
	text, _ := t.current()
	t.id = m.count - 1
	m.texts = append(m.texts, t)

	e.kind = C.ELEMENT_TEXT
	e.text.text = m.cstring(text)
	return nil
}
