package gui

import (
	"math"
	"testing"
)

const (
	bitA = 1 << 0
	bitB = 1 << 1
)

func TestGamepadKeys(t *testing.T) {
	resetKeys()
	resetGamepads()
	padFocus(true)
	app := &App{}
	pad := app.Gamepad(0)
	a := pad.Key("A")

	padChanged(0, padState{connected: true, buttons: bitA})
	padChanged(0, padState{connected: true})
	if a.Pressed() || !a.Click() || a.Click() {
		t.Error("um aperto rápido deve contar um Click")
	}
	if app.Gamepad(1).Key("a").Click() || app.Key("a").Click() {
		t.Error("o botão vazou para outro controle ou para o teclado")
	}

	padChanged(0, padState{connected: true, buttons: bitA})
	guiKey(nil, false)
	if !a.Pressed() {
		t.Error("soltar o teclado não deve soltar o controle")
	}

	padChanged(0, padState{})
	if a.Pressed() || pad.Connected() {
		t.Error("desconectar deve soltar tudo")
	}
}

func TestGamepadFocus(t *testing.T) {
	resetKeys()
	resetGamepads()
	padFocus(true)
	pad := (&App{}).Gamepad(3)
	a, b := pad.Key("a"), pad.Key("b")
	held := padState{connected: true, buttons: bitA, lx: 1, lt: 1}

	padChanged(3, held)
	a.Click()
	padFocus(false)
	x, _ := pad.LeftStick()
	lt, _ := pad.Triggers()
	if a.Pressed() || x != 0 || lt != 0 || !pad.Connected() {
		t.Error("sem foco, tudo deve estar solto e o controle conectado")
	}

	padChanged(3, padState{connected: true, buttons: bitA | bitB})
	if b.Pressed() || b.Click() {
		t.Error("apertos sem foco não contam")
	}
	padFocus(true)
	if a.Pressed() || b.Pressed() || a.Click() || b.Click() {
		t.Error("botões segurados ao voltar o foco só contam após um novo aperto")
	}
	padChanged(3, padState{connected: true})
	padChanged(3, held)
	if !a.Click() {
		t.Error("o botão deveria voltar a contar")
	}
}

func TestGamepadSticks(t *testing.T) {
	resetGamepads()
	padFocus(true)
	pad := (&App{}).Gamepad(0)

	padChanged(0, padState{connected: true, lx: 0.2, ly: 0.1, rx: 1, ry: 1, rt: 0.5})
	if x, y := pad.LeftStick(); x != 0 || y != 0 {
		t.Errorf("zona morta: %v, %v", x, y)
	}
	if x, y := pad.RightStick(); math.Abs(math.Hypot(x, y)-1) > 1e-9 || x != y {
		t.Errorf("canto deve ter comprimento 1: %v, %v", x, y)
	}
	if l, r := pad.Triggers(); l != 0 || r != 0.5 {
		t.Errorf("gatilhos: %v, %v", l, r)
	}
	padChanged(0, padState{connected: true, lx: -1})
	if x, y := pad.LeftStick(); x != -1 || y != 0 {
		t.Errorf("fim de curso: %v, %v", x, y)
	}
}

func TestGamepadNames(t *testing.T) {
	app := &App{}
	for name, call := range map[string]func(){
		"índice -1": func() { app.Gamepad(-1) },
		"índice 4":  func() { app.Gamepad(4) },
		"botão z":   func() { app.Gamepad(0).Key("z") },
	} {
		func() {
			defer func() {
				if recover() == nil {
					t.Errorf("%s não deu panic", name)
				}
			}()
			call()
		}()
	}
}

func BenchmarkGamepadKey(b *testing.B) {
	g := (&App{}).Gamepad(0)
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		_ = g.Key("A")
	}
}
