package gui

/*
#include <stdlib.h>
#include "types/app.h"

extern void guiInvoke(uintptr_t fn_id);
extern void guiInputChanged(uintptr_t fn_id, char *value);
*/
import "C"
import (
	"fmt"
	"runtime"
	"slices"
	"unsafe"
)

func (a *App) Start() {
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()

	style, err := a.style.toC(defaultColor, "block")
	if err != nil {
		panic(fmt.Sprintf("gui: app: %v", err))
	}
	a.c.style = style

	m := &mounter{}
	defer m.free()
	a.c.children, a.c.children_len, err = m.children(a.nodes, a.style.textColor(defaultColor))
	if err != nil {
		panic("gui: " + err.Error())
	}
	defer func() { a.c.children, a.c.children_len = nil, 0 }()

	if a.loop == nil {
		a.loop = newLoop()
	}
	a.loop.texts = m.texts
	running.Store(a.loop)
	go a.loop.run()
	defer func() {
		running.CompareAndSwap(a.loop, nil)
		close(a.loop.stop)
	}()

	C.engine_set_async_handler(C.AsyncHandler(C.guiInvoke))
	C.engine_set_change_handler(C.ChangeHandler(C.guiInputChanged))
	C.engine_start(&a.c)
}

type mounter struct {
	release []func()
	count   uintptr
	texts   []*Texts
}

func (m *mounter) free() {
	for _, release := range slices.Backward(m.release) {
		release()
	}
	m.release = nil
}

func (m *mounter) cstring(s string) *C.char {
	p := C.CString(s)
	m.release = append(m.release, func() { C.free(unsafe.Pointer(p)) })
	return p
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

func (m *mounter) children(nodes []element, color string) (*C.Element, C.size_t, error) {
	if len(nodes) == 0 {
		return nil, 0, nil
	}
	arr := (*C.Element)(C.calloc(C.size_t(len(nodes)), C.size_t(unsafe.Sizeof(C.Element{}))))
	m.release = append(m.release, func() { C.free(unsafe.Pointer(arr)) })
	elements := unsafe.Slice(arr, len(nodes))
	for i, n := range nodes {
		m.count++
		if err := n.mount(&elements[i], color, m); err != nil {
			return nil, 0, err
		}
	}
	return arr, C.size_t(len(nodes)), nil
}

func (c *Containers) mount(e *C.Element, color string, m *mounter) error {
	if err := c.Style.apply(e, color, "block"); err != nil {
		return fmt.Errorf("%s: %w", c.name, err)
	}
	e.kind = c.kind
	var err error
	e.children, e.children_len, err = m.children(c.nodes, c.Style.textColor(color))
	return err
}

func (b *Buttons) mount(e *C.Element, color string, m *mounter) error {
	if err := b.Style.apply(e, color, "inline"); err != nil {
		return fmt.Errorf("button %q: %w", b.Text, err)
	}
	e.kind = C.ELEMENT_BUTTON
	e.button.text = m.cstring(b.Text)
	e.button.on_click = m.callback(b.fn)
	return nil
}

func (in *Inputs) mount(e *C.Element, color string, m *mounter) error {
	if err := in.Style.apply(e, color, "inline"); err != nil {
		return fmt.Errorf("input %q: %w", in.Placeholder, err)
	}
	e.kind = C.ELEMENT_INPUT
	e.input.value = m.cstring(in.Value())
	e.input.placeholder = m.cstring(in.Placeholder)
	e.input.on_change = m.register(in)
	return nil
}

func (t *Texts) mount(e *C.Element, color string, m *mounter) error {
	if err := t.Style.apply(e, color, "inline"); err != nil {
		return fmt.Errorf("text %q: %w", t.Text, err)
	}
	text := t.Text
	if t.read != nil {
		text, _ = t.read()
	}
	t.shown = text
	t.id = m.count - 1
	m.texts = append(m.texts, t)

	e.kind = C.ELEMENT_TEXT
	e.text.text = m.cstring(text)
	return nil
}
