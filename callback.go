package gui

/*
#include "types/app.h"
*/
import "C"
import (
	"sync"
	"sync/atomic"
	"unsafe"
)

var callbacks = struct {
	sync.Mutex
	next uintptr
	fns  map[uintptr]any
}{fns: map[uintptr]any{}}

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
	callbacks.fns[callbacks.next] = v
	return C.uintptr_t(callbacks.next)
}

func unregisterCallback(id C.uintptr_t) {
	callbacks.Lock()
	delete(callbacks.fns, uintptr(id))
	callbacks.Unlock()
}

func lookup(id C.uintptr_t) any {
	callbacks.Lock()
	defer callbacks.Unlock()
	return callbacks.fns[uintptr(id)]
}

type loop struct {
	mu    sync.Mutex
	queue []func()
	wake  chan struct{}
	stop  chan struct{}
	texts []*Texts
}

var running atomic.Pointer[loop]

func newLoop() *loop {
	return &loop{wake: make(chan struct{}, 1), stop: make(chan struct{})}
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

func (l *loop) run() {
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
			fn()
			batch[i] = nil
			l.refresh()
		}
	}
}

func (l *loop) refresh() {
	for _, t := range l.texts {
		if s, changed := t.current(); changed {
			C.engine_set_text(C.uintptr_t(t.id), (*C.char)(unsafe.Pointer(unsafe.StringData(s))), C.size_t(len(s)))
		}
	}
}

//export guiInvoke
func guiInvoke(id C.uintptr_t) {
	if fn, ok := lookup(id).(func()); ok {
		if l := running.Load(); l != nil {
			l.post(fn)
		}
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
	in.value = value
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
