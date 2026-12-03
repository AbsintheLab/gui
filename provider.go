package gui

/*
#include "app.h"
*/
import "C"
import "runtime"

func (a *App) Start() {
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()

	C.engine_start(&a.c)
}
