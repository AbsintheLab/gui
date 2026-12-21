package gui

import (
	"math"
	"strings"
	"testing"
	"time"
	"unsafe"
)

func TestPageAsyncPerMount(t *testing.T) {
	a := New()
	a.Async(func() {})
	visits := 0
	a.Page("/", func(c *Container) {
		visits++
		visit := visits
		a.Async(func() { visits = -visit }).Every(time.Second)
	})
	a.page = "/"

	first, err := a.mount()
	if err != nil {
		t.Fatal(err)
	}
	second, err := a.mount()
	if err != nil {
		t.Fatal(err)
	}
	defer first.free()
	defer second.free()

	if len(a.asyncTasks) != 1 {
		t.Fatalf("asyncTasks cresceu para %d", len(a.asyncTasks))
	}
	if first.tasksLen != 1 || second.tasksLen != 1 {
		t.Fatalf("tarefas da página = %d e %d, want 1 e 1", first.tasksLen, second.tasksLen)
	}
	run := func(m *mounter) {
		switch f := lookup(unsafe.Slice(m.tasks, 1)[0].fn_id).(type) {
		case func():
			f()
		case *tickFunc:
			f.run()
		}
	}

	a.mounted = second
	run(first)
	if visits != 2 {
		t.Fatalf("tarefa da página antiga rodou: visits = %d", visits)
	}
	run(second)
	if visits != -2 {
		t.Fatalf("visits = %d, want -2 (estado da visita atual)", visits)
	}
}

func TestPageAsyncWaitGuarded(t *testing.T) {
	a := New()
	ran := false
	a.Page("/", func(c *Container) { a.Async(func() { ran = true }).Wait() })
	a.page = "/"
	m, err := a.mount()
	if err != nil {
		t.Fatal(err)
	}
	defer m.free()
	fn, ok := lookup(unsafe.Slice(m.tasks, 1)[0].fn_id).(awaitFunc)
	if !ok {
		t.Fatal("tarefa com Wait não registrada como awaitFunc")
	}
	fn()
	if ran {
		t.Fatal("rodou sem a página montada")
	}
	a.mounted = m
	fn()
	if !ran {
		t.Fatal("não rodou com a página montada")
	}
}

func TestNavigateUnknown(t *testing.T) {
	a := New().Page("/", func(c *Container) {})
	if err := a.Navigate("/nope"); err == nil || !strings.Contains(err.Error(), "/nope") {
		t.Fatalf("Navigate(/nope) = %v", err)
	}
	if len(a.loop.queue) != 0 {
		t.Fatal("Navigate inválido enfileirou a troca")
	}
	if err := a.Navigate("/"); err != nil {
		t.Fatal(err)
	}
	if len(a.loop.queue) != 1 {
		t.Fatal("Navigate válido não enfileirou a troca")
	}
}

func TestInvalidValuesPanic(t *testing.T) {
	nan := float32(math.NaN())
	cases := map[string]func(a *App){
		"Page nil":         func(a *App) { a.Page("/", nil) },
		"Async nil":        func(a *App) { a.Async(nil) },
		"SetSize 0":        func(a *App) { a.SetSize(0, 100) },
		"SetSize NaN":      func(a *App) { a.SetSize(100, nan) },
		"SetMaxWidth -1":   func(a *App) { a.SetMaxWidth(-1) },
		"SetFPS -1":        func(a *App) { a.SetFPS(-1) },
		"Div display":      func(a *App) { a.Div(&Styles{Display: "flex"}) },
		"Div height":       func(a *App) { a.Div(&Styles{Height: -1}) },
		"Mobile height":    func(a *App) { a.Div(&Styles{Mobile: &Styles{Height: -1}}) },
		"Percent 0":        func(a *App) { Percent(0) },
		"SetStyle Percent": func(a *App) { a.SetStyle(&Styles{Width: Percent(50)}) },
		"Text padding":     func(a *App) { a.Text(&Styles{PaddingTop: nan}) },
		"Button hover":     func(a *App) { a.Button(&Styles{Hover: &Styles{Height: -1}}) },
		"SetStyle color":   func(a *App) { a.SetStyle(&Styles{BackgroundColor: "#12"}) },
		"Vulkan SetSize":   func(a *App) { a.Vulkan(nil).SetSize(-5, 10) },
		"WebView SetSize":  func(a *App) { a.WebView(nil).SetSize(10, float32(math.Inf(1))) },
	}
	for name, fn := range cases {
		func() {
			defer func() {
				if recover() == nil {
					t.Errorf("%s não deu panic", name)
				}
			}()
			fn(New())
		}()
	}

	a := New().SetSize(800, 600).SetFPS(0).SetFPS(144)
	a.Div(&Styles{MarginTop: -10, Width: 0})
	a.Page("/", func(c *Container) {})
}

func TestMountRejectsBadSize(t *testing.T) {
	a := New()
	d := a.Div(nil)
	d.Style.Height = -3
	m, err := a.mount()
	if err == nil {
		m.free()
		t.Fatal("mount aceitou Height negativo")
	}
	if !strings.Contains(err.Error(), "Height") {
		t.Fatalf("erro sem o nome do campo: %v", err)
	}
}

func TestEveryBounds(t *testing.T) {
	a := &App{}
	if got := a.Async(func() {}).Every(0); got.Ticks != nil {
		t.Fatal("Every(0) must not repeat")
	}
	if got := a.Async(func() {}).Every(time.Nanosecond); *got.Ticks != time.Millisecond {
		t.Fatal("Every must floor at 1ms")
	}
}

func TestTickFuncCoalesces(t *testing.T) {
	n := 0
	f := newTickFunc(func() { n++ })
	f.queued.Store(true)
	f.run()
	if n != 1 || f.queued.Load() {
		t.Fatal("run must clear queued and call fn once")
	}
}
