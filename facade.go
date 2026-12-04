package gui

/*
#cgo windows CPPFLAGS: -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DCOBJMACROS -D_WIN32_WINNT=0x0A00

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
#include "engine/iphone_daemon.c"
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
	"reflect"
	"strconv"
	"strings"
	"sync"
	"time"
	"unsafe"
)

//go:embed engine types
var _ embed.FS

var (
	errInvalidDisplay = errors.New("invalid display value")
	errInvalidCursor  = errors.New("invalid cursor value")
	errInvalidColor   = errors.New("invalid color value")
)

type App struct {
	children
	c          C.App
	style      Styles
	asyncTasks []*AsyncFunc
	loop       *loop
}

type children struct {
	nodes []element
}

type element interface {
	mount(e *C.Element, color string, m *mounter) error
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
}

type Inputs struct {
	Placeholder string
	Style       Styles
	mu          sync.Mutex
	value       string
	queued      bool
	fn          func(value string)
}

type Texts struct {
	Text  string
	Style Styles
	read  func() (string, bool)
	shown string
	id    uintptr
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
	Hover                 *Styles
}

// Main

func New() *App {
	return (&App{loop: newLoop()}).SetTitle("app").SetSize(400, 400)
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
		a.style.merge(*style)
	}
	return a
}

func (a *App) SetSize(width, height float32) *App {
	a.style.Width = width
	a.style.Height = height
	return a
}

func (a *App) SetMaxWidth(width float32) *App {
	a.style.MaxWidth = width
	return a
}

func (a *App) SetMaxHeight(height float32) *App {
	a.style.MaxHeight = height
	return a
}

func (a *App) SetMinWidth(width float32) *App {
	a.style.MinWidth = width
	return a
}

func (a *App) SetMinHeight(height float32) *App {
	a.style.MinHeight = height
	return a
}

// Async

func (a *App) Async(fn func()) *AsyncFunc {
	task := &AsyncFunc{
		fn: fn,
	}
	a.asyncTasks = append(a.asyncTasks, task)
	return task
}

func (af *AsyncFunc) Every(d time.Duration) *AsyncFunc {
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

// Containers

func (c *children) Div(style *Styles) *Containers {
	return c.container(C.ELEMENT_DIV, "div", style)
}

func (c *children) Main(style *Styles) *Containers {
	return c.container(C.ELEMENT_MAIN, "main", style)
}

func (c *children) Aside(style *Styles) *Containers {
	return c.container(C.ELEMENT_ASIDE, "aside", style)
}

func (c *children) Nav(style *Styles) *Containers {
	return c.container(C.ELEMENT_NAV, "nav", style)
}

func (c *children) Section(style *Styles) *Containers {
	return c.container(C.ELEMENT_SECTION, "section", style)
}

func (c *children) Footer(style *Styles) *Containers {
	return c.container(C.ELEMENT_FOOTER, "footer", style)
}

func (c *children) container(kind C.ElementKind, name string, style *Styles) *Containers {
	el := &Containers{kind: kind, name: name}
	if style != nil {
		el.Style = *style
	}
	c.nodes = append(c.nodes, el)
	return el
}

// Button

func (c *children) Button(style *Styles) *Buttons {
	b := &Buttons{}
	if style != nil {
		b.Style = *style
	}
	c.nodes = append(c.nodes, b)
	return b
}

func (b *Buttons) SetText(text string) *Buttons {
	b.Text = text
	return b
}

func (b *Buttons) OnClick(fn func()) *Buttons {
	b.fn = fn
	return b
}

// Input

func (c *children) Input(style *Styles) *Inputs {
	in := &Inputs{}
	if style != nil {
		in.Style = *style
	}
	c.nodes = append(c.nodes, in)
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
	return in
}

func (in *Inputs) OnChange(fn func(value string)) *Inputs {
	in.mu.Lock()
	in.fn = fn
	in.mu.Unlock()
	return in
}

func (in *Inputs) Value() string {
	in.mu.Lock()
	defer in.mu.Unlock()
	return in.value
}

// Text

func (c *children) Text(style *Styles) *Texts {
	t := &Texts{}
	if style != nil {
		t.Style = *style
	}
	c.nodes = append(c.nodes, t)
	return t
}

func (t *Texts) SetText(text string) *Texts {
	t.Text = text
	return t
}

func (t *Texts) Bind(ptr any) *Texts {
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
	default:
		v := reflect.ValueOf(ptr)
		if v.Kind() != reflect.Pointer || v.IsNil() {
			panic(fmt.Sprintf("gui: Bind precisa de um ponteiro, ex.: Bind(&valor), recebeu %T", ptr))
		}
		elem := v.Elem()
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

func watch[T comparable](p *T, format func(T) string) func() (string, bool) {
	var last T
	first := true
	return func() (string, bool) {
		v := *p
		if !first && v == last {
			return "", false
		}
		last, first = v, false
		return format(v), true
	}
}

func (t *Texts) current() (string, bool) {
	if t.read != nil {
		return t.read()
	}
	if t.Text == t.shown {
		return "", false
	}
	t.shown = t.Text
	return t.Text, true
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

func (s Styles) textColor(inherited string) string {
	if s.Color != "" {
		return s.Color
	}
	return inherited
}

func (s Styles) toC(inheritedColor, defaultDisplay string) (C.Style, error) {
	textColor := s.textColor(inheritedColor)
	borderColor := s.BorderColor
	if borderColor == "" {
		borderColor = textColor
	}

	color, err := parseColor("Color", textColor)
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

	return C.Style{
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
	}, nil
}

func (s *Styles) apply(e *C.Element, inheritedColor, defaultDisplay string) error {
	style, err := s.toC(inheritedColor, defaultDisplay)
	if err != nil {
		return err
	}
	e.style = style
	if s.Hover == nil {
		return nil
	}
	h := *s
	h.merge(*s.Hover)
	h.Hover = nil
	if e.hover, err = h.toC(inheritedColor, defaultDisplay); err != nil {
		return fmt.Errorf("hover: %w", err)
	}
	e.has_hover = true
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
	}
	return 0, fmt.Errorf("display: %w %q (use \"inline\" or \"block\")", errInvalidDisplay, s)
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
	return 0, fmt.Errorf("cursor: %w %q (use auto, default, pointer, text, move, not-allowed, wait, progress, crosshair, help, ew-resize, ns-resize, nwse-resize, nesw-resize or none)", errInvalidCursor, s)
}

func parseColor(field, s string) (uint32, error) {
	value := strings.TrimSpace(s)
	if value == "" || strings.EqualFold(value, "transparent") {
		return 0, nil
	}

	if hex, ok := strings.CutPrefix(value, "#"); ok {
		if len(hex) == 3 || len(hex) == 4 {
			var full strings.Builder
			for _, c := range hex {
				full.WriteRune(c)
				full.WriteRune(c)
			}
			hex = full.String()
		}
		if len(hex) == 6 {
			hex += "ff"
		}
		if len(hex) == 8 {
			if v, err := strconv.ParseUint(hex, 16, 32); err == nil {
				return uint32(v), nil
			}
		}
	}

	return 0, fmt.Errorf("%s: %w %q (use #RGB, #RGBA, #RRGGBB or #RRGGBBAA)", field, errInvalidColor, s)
}
