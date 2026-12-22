package gui

/*
#include <string.h>
#include "types/app.h"
*/
import "C"
import (
	"encoding/binary"
	"fmt"
	"os"
	"runtime/debug"
	"slices"
	"strings"
	"sync"
	"sync/atomic"
	"time"
	"unicode"
	"unicode/utf8"
	"unsafe"

	"github.com/AbsintheLab/gui/internal/web"
)

const (
	cbChunkBits = 10
	cbChunkSize = 1 << cbChunkBits
	cbChunks    = 1 << 14
)

type cbChunk [cbChunkSize]atomic.Pointer[any]

var callbacks struct {
	sync.Mutex
	next   uintptr
	chunks [cbChunks]atomic.Pointer[cbChunk]
}

func registerCallback(fn func()) C.uintptr_t {
	if fn == nil {
		return 0
	}
	return register(fn)
}

func register(v any) C.uintptr_t {
	callbacks.Lock()
	defer callbacks.Unlock()
	callbacks.next++
	id := callbacks.next
	hi := id >> cbChunkBits
	if hi >= cbChunks {
		panic("gui: callback table full")
	}
	c := callbacks.chunks[hi].Load()
	if c == nil {
		c = new(cbChunk)
		callbacks.chunks[hi].Store(c)
	}
	c[id&(cbChunkSize-1)].Store(&v)
	return C.uintptr_t(id)
}

func unregisterCallback(id C.uintptr_t) {
	hi := uintptr(id) >> cbChunkBits
	if hi >= cbChunks {
		return
	}
	if c := callbacks.chunks[hi].Load(); c != nil {
		c[uintptr(id)&(cbChunkSize-1)].Store(nil)
	}
}

func lookup(id C.uintptr_t) any {
	hi := uintptr(id) >> cbChunkBits
	if hi >= cbChunks {
		return nil
	}
	c := callbacks.chunks[hi].Load()
	if c == nil {
		return nil
	}
	if p := c[uintptr(id)&(cbChunkSize-1)].Load(); p != nil {
		return *p
	}
	return nil
}

type loop struct {
	mu      sync.Mutex
	queue   []func()
	wake    chan struct{}
	stop    chan struct{}
	done    chan struct{}
	texts   []*Texts
	buttons []*Buttons
	inputs  []*Inputs
	batch   []byte
	dirty   atomic.Bool
	rebuild func() // sends elements added after the mount to the window
	back    func() // App.Back, for the phone's back button
}

var running atomic.Pointer[loop]

func newLoop() *loop {
	return &loop{wake: make(chan struct{}, 1), stop: make(chan struct{}), done: make(chan struct{})}
}

func (l *loop) post(fn func()) {
	l.mu.Lock()
	l.queue = append(l.queue, fn)
	l.mu.Unlock()
	select {
	case l.wake <- struct{}{}:
	default:
	}
}

func (l *loop) kick() {
	l.dirty.Store(true)
	select {
	case l.wake <- struct{}{}:
	default:
	}
}

func kick() {
	if l := running.Load(); l != nil {
		l.kick()
	}
}

func (l *loop) run() {
	defer close(l.done)
	var batch []func()
	for {
		select {
		case <-l.wake:
		case <-l.stop:
			return
		}
		l.mu.Lock()
		batch, l.queue = l.queue, batch[:0]
		l.mu.Unlock()
		for i, fn := range batch {
			safe(fn)
			batch[i] = nil
		}
		if l.rebuild != nil {
			l.rebuild()
		}
		if l.dirty.Swap(false) || len(batch) > 0 {
			l.refresh()
		}
	}
}

func safe(fn func()) {
	defer func() {
		if r := recover(); r != nil {
			fmt.Fprintf(os.Stderr, "gui: panic in callback: %v\n%s", r, debug.Stack())
		}
	}()
	fn()
}

const inputFlag = 1 << 63

func clean(s string) string {
	if utf8.ValidString(s) && strings.IndexByte(s, 0) < 0 {
		return s
	}
	return strings.ReplaceAll(strings.ToValidUTF8(s, "\uFFFD"), "\x00", "")
}

func appendRecord(b []byte, id uint64, s string) []byte {
	s = clean(s)
	b = binary.NativeEndian.AppendUint64(b, id)
	b = binary.NativeEndian.AppendUint64(b, uint64(len(s)))
	return append(b, s...)
}

func (l *loop) refresh() {
	b := l.batch[:0]
	for _, t := range l.texts {
		if s, changed := t.current(); changed {
			b = appendRecord(b, uint64(t.id), s)
		}
	}
	for _, t := range l.buttons {
		t.mu.Lock()
		s, changed := t.Text, t.Text != t.shown
		t.shown = s
		t.mu.Unlock()
		if changed {
			b = appendRecord(b, uint64(t.id), s)
		}
	}
	for _, in := range l.inputs {
		in.mu.Lock()
		v, changed := in.value, in.value != in.shown
		in.shown = v
		in.mu.Unlock()
		if changed {
			b = appendRecord(b, uint64(in.id)|inputFlag, v)
		}
	}
	l.batch = b
	if len(b) > 0 {
		C.engine_set_texts((*C.char)(unsafe.Pointer(&b[0])), C.size_t(len(b)))
	}
}

// awaitFunc marks an Async task with Wait(): guiInvoke blocks until the loop has run it,
// so the engine's scheduler does not fire it again while it is still running.
type awaitFunc func()

type tickFunc struct {
	fn     func()
	queued atomic.Bool
}

func newTickFunc(fn func()) *tickFunc { return &tickFunc{fn: fn} }

func (t *tickFunc) run() {
	t.queued.Store(false)
	t.fn()
}

//export guiInvoke
func guiInvoke(id C.uintptr_t) {
	l := running.Load()
	if l == nil {
		return
	}
	switch fn := lookup(id).(type) {
	case func():
		l.post(fn)
	case *frameFunc:
		fn.tick(l)
	case *tickFunc:
		if !fn.queued.Swap(true) {
			l.post(fn.run)
		}
	case awaitFunc:
		done := make(chan struct{})
		l.post(func() {
			defer close(done)
			fn()
		})
		select {
		case <-done:
		case <-l.stop:
		}
	}
}

//export guiBack
func guiBack() {
	if l := running.Load(); l != nil {
		l.back()
	}
}

//export guiInputChanged
func guiInputChanged(id C.uintptr_t, value *C.char) {
	if in, ok := lookup(id).(*Inputs); ok {
		in.changed(C.GoString(value))
	}
}

func (in *Inputs) changed(value string) {
	l := running.Load()
	in.mu.Lock()
	in.value, in.shown = value, value
	post := l != nil && in.fn != nil && !in.queued
	if post {
		in.queued = true
	}
	in.mu.Unlock()
	if post {
		l.post(in.notify)
	}
}

func (in *Inputs) notify() {
	in.mu.Lock()
	in.queued = false
	value, fn := in.value, in.fn
	in.mu.Unlock()
	if fn != nil {
		fn(value)
	}
}

type keyState struct {
	down    bool
	since   time.Time
	presses uint64                   // physical presses so far; auto-repeat does not count
	clicked uint64                   // presses already reported by Click
	held    map[time.Duration]uint64 // press already reported by Hold, per duration
}

var keys = struct {
	sync.Mutex
	state map[string]*keyState
}{state: map[string]*keyState{}}

func resetKeys() {
	keys.Lock()
	clear(keys.state)
	keys.Unlock()
}

// keyLocked returns the state of a key; keys must be locked.
func keyLocked(name string) *keyState {
	k := keys.state[name]
	if k == nil {
		k = &keyState{}
		keys.state[strings.Clone(name)] = k
	}
	return k
}

//export guiKey
func guiKey(key *C.char, down C.bool) {
	keys.Lock()
	defer keys.Unlock()
	if key == nil {
		for name, k := range keys.state {
			// Gamepad buttons follow the window's focus, not the keyboard's (see padFocus).
			if !strings.HasPrefix(name, "pad") {
				k.down = false
			}
		}
		return
	}
	setKeyLocked(unsafe.String((*byte)(unsafe.Pointer(key)), C.strlen(key)), bool(down))
}

// setKeyLocked records a press or release; keys must be locked.
func setKeyLocked(name string, down bool) {
	k := keyLocked(name)
	switch {
	case down && !k.down:
		k.down = true
		k.since = time.Now()
		k.presses++
	case !down:
		k.down = false
	}
}

// Key is a keyboard key, polled from OnFrame, Async or any callback.
// Names: the character the key types without modifiers ("w", "1", ",", "-"), or "space", "shift",
// "ctrl", "alt", "enter", "escape", "tab", "backspace", "delete", "insert", "home", "end",
// "pageup", "pagedown", "up", "down", "left", "right", "capslock", "numlock", "scrolllock",
// "super", "menu", "print", "pause", "f1" to "f12".
// Aliases such as "return", "esc", "control", "comma" and "kp_enter" are accepted.
// Typing into a focused Input does not count, and every key is released when the window loses focus.
type Key struct {
	name string
}

// Key panics on a name that no key has.
func (a *App) Key(name string) Key {
	key := lowerKey(name)
	if a, ok := keyAliases[key]; ok {
		key = a
	}
	if !validKey(key) {
		panic(fmt.Sprintf("gui: Key: there is no key named %q", name))
	}
	return Key{key}
}

const lowerLetters = "abcdefghijklmnopqrstuvwxyz"

func lowerKey(name string) string {
	if len(name) == 1 && name[0] >= 'A' && name[0] <= 'Z' {
		i := name[0] - 'A'
		return lowerLetters[i : i+1]
	}
	return strings.ToLower(name)
}

var namedKeys = []string{
	"space", "shift", "ctrl", "alt", "enter", "escape", "tab", "backspace",
	"delete", "insert", "home", "end", "pageup", "pagedown", "up", "down", "left", "right",
	"f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12",
	"capslock", "numlock", "scrolllock", "super", "menu", "print", "pause",
	"mouseleft", "mouseright", "mousemiddle",
}

var keyAliases = map[string]string{
	"return": "enter", "esc": "escape", "control": "ctrl", "del": "delete", "ins": "insert",
	"pgup": "pageup", "pgdn": "pagedown", "pgdown": "pagedown", "spacebar": "space", "ret": "enter",
	"win": "super", "windows": "super", "cmd": "super", "meta": "super", "option": "alt",
	"comma": ",", "period": ".", "dot": ".", "minus": "-", "plus": "+", "equals": "=", "slash": "/",
	"backslash": "\\", "semicolon": ";", "quote": "'", "backtick": "`", "grave": "`",
	"lshift": "shift", "rshift": "shift", "lctrl": "ctrl", "rctrl": "ctrl", "lalt": "alt", "ralt": "alt",
	"kp_enter": "enter", "kpenter": "enter", "caps": "capslock", "printscreen": "print",
}

func validKey(name string) bool {
	if r, size := utf8.DecodeRuneInString(name); size > 0 && size == len(name) {
		return unicode.IsGraphic(r) && !unicode.IsSpace(r)
	}
	return slices.Contains(namedKeys, name)
}

// Pressed reports whether the key is held down right now.
func (k Key) Pressed() bool {
	keys.Lock()
	defer keys.Unlock()
	return keyLocked(k.name).down
}

// Click reports whether the key was pressed since the last Click call for it,
// so each press counts once even if it happened between two frames.
func (k Key) Click() bool {
	keys.Lock()
	defer keys.Unlock()
	s := keyLocked(k.name)
	if s.presses == s.clicked {
		return false
	}
	s.clicked = s.presses
	return true
}

// Hold reports, once per press, that the key has been held for at least d.
// Releasing earlier does not count; use Pressed for "while held".
func (k Key) Hold(d time.Duration) bool {
	keys.Lock()
	defer keys.Unlock()
	s := keyLocked(k.name)
	if !s.down || time.Since(s.since) < d || s.held[d] == s.presses {
		return false
	}
	if s.held == nil {
		s.held = map[time.Duration]uint64{}
	}
	s.held[d] = s.presses
	return true
}

// frameFunc is a per-frame callback. A frame is only queued once the previous one
// has run, so a slow callback skips frames instead of piling them up.
type frameFunc struct {
	fn     func(dt float64)
	queued atomic.Bool
	last   time.Time // touched only on the loop goroutine
	post   func()
	dead   atomic.Bool
}

func (f *frameFunc) tick(l *loop) {
	if !f.dead.Load() && !f.queued.Swap(true) {
		if f.post == nil {
			f.post = f.run
		}
		l.post(f.post)
	}
}

func (f *frameFunc) run() {
	f.queued.Store(false)
	now := time.Now()
	dt := 0.0
	if !f.last.IsZero() {
		dt = now.Sub(f.last).Seconds()
	}
	f.last = now
	defer func() {
		if r := recover(); r != nil {
			f.dead.Store(true)
			fmt.Fprintf(os.Stderr, "gui: panic in OnFrame, callback disabled: %v\n%s", r, debug.Stack())
		}
	}()
	f.fn(dt)
}

var mouse = struct {
	sync.Mutex
	dx, dy           float64
	x, y             float64
	scrollX, scrollY float64
	locked           bool
}{}

func resetMouse() {
	mouse.Lock()
	mouse.dx, mouse.dy, mouse.locked = 0, 0, false
	mouse.x, mouse.y, mouse.scrollX, mouse.scrollY = 0, 0, 0, 0
	mouse.Unlock()
}

//export guiMouse
func guiMouse(kind C.int32_t, x, y C.double) {
	mouse.Lock()
	defer mouse.Unlock()
	switch kind {
	case C.GUI_MOUSE_MOVE:
		mouse.dx += float64(x)
		mouse.dy += float64(y)
	case C.GUI_MOUSE_POSITION:
		mouse.x, mouse.y = float64(x), float64(y)
	case C.GUI_MOUSE_SCROLL:
		mouse.scrollX += float64(x)
		mouse.scrollY += float64(y)
	case C.GUI_MOUSE_LOCK:
		mouse.locked = x != 0
	}
}

//export guiMotion
func guiMotion(dx, dy, x, y C.double) {
	mouse.Lock()
	mouse.dx += float64(dx)
	mouse.dy += float64(dy)
	mouse.x, mouse.y = float64(x), float64(y)
	mouse.Unlock()
}

//export guiWebEvent
func guiWebEvent(id C.uint64_t, kind C.int32_t, data *C.char) {
	l := running.Load()
	if l == nil {
		return
	}
	text := C.GoString(data)
	l.post(func() { web.Handle(uint64(id), int32(kind), text) })
}

// Mouse is the window's mouse, polled from OnFrame, Async or any callback.
// Its buttons are keys: app.Key("mouseleft"), "mouseright" and "mousemiddle".
type Mouse struct{}

// Mouse returns the mouse. Call it before Start: only then does the engine report position and
// movement (an app that never calls it pays nothing per mouse event) and can the app lock the pointer;
// on a Linux Wayland desktop that makes the window open through XWayland
// (unless GDK_BACKEND is set), since GTK 3 cannot lock the pointer on Wayland itself.
func (a *App) Mouse() Mouse {
	a.pointerLock = true
	return Mouse{}
}

// Lock hides the cursor and keeps it inside the window, so Move keeps reporting
// movement past the screen edges. It only works while the window has focus;
// Escape and losing focus unlock it.
func (Mouse) Lock() {
	C.engine_set_mouse_lock(true)
}

func (Mouse) Unlock() {
	C.engine_set_mouse_lock(false)
}

// Locked reports whether the pointer is locked right now.
func (Mouse) Locked() bool {
	mouse.Lock()
	defer mouse.Unlock()
	return mouse.locked
}

// Move returns how far the mouse moved since the last Move call, in pixels
// (raw mouse units on Windows while locked). Right and down are positive.
func (Mouse) Move() (dx, dy float64) {
	mouse.Lock()
	defer mouse.Unlock()
	dx, dy = mouse.dx, mouse.dy
	mouse.dx, mouse.dy = 0, 0
	return dx, dy
}

// Position returns where the cursor is, from the window's top-left corner, in the units of Styles.
// It keeps the last value while the cursor is outside the window, over a WebView or locked.
func (Mouse) Position() (x, y float64) {
	mouse.Lock()
	defer mouse.Unlock()
	return mouse.x, mouse.y
}

// Scroll returns how many notches the wheel turned since the last Scroll call.
// Right and down are positive; touchpads may report fractions.
func (Mouse) Scroll() (dx, dy float64) {
	mouse.Lock()
	defer mouse.Unlock()
	dx, dy = mouse.scrollX, mouse.scrollY
	mouse.scrollX, mouse.scrollY = 0, 0
	return dx, dy
}
