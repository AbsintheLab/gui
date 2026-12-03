package gui

/*
#include <stdlib.h>
#include "app.h"
*/
import "C"
import (
	"time"
	"unsafe"
)

type App struct {
	c          C.App
	asyncTasks []*AsyncFunc
}

type AsyncFunc struct {
	Ticks    *time.Duration
	AwaitEnd bool
	ExecIn   []time.Time
	fn       func()
}

// Main

func New() *App {
	return (&App{}).SetTitle("app").SetSize(400, 400)
}

// View

func (a *App) SetTitle(title string) *App {
	if a.c.title != nil {
		C.free(unsafe.Pointer(a.c.title))
	}
	a.c.title = C.CString(title)
	return a
}

func (a *App) SetSize(width, height float32) *App {
	a.c.width = C.float(width)
	a.c.height = C.float(height)
	return a
}

func (a *App) SetMaxWidth(width float32) *App {
	a.c.max_width = C.float(width)
	return a
}

func (a *App) SetMaxHeight(height float32) *App {
	a.c.max_height = C.float(height)
	return a
}

func (a *App) SetMinWidth(width float32) *App {
	a.c.min_width = C.float(width)
	return a
}

func (a *App) SetMinHeight(height float32) *App {
	a.c.min_height = C.float(height)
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
