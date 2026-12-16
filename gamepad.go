package gui

/*
#include "types/app.h"
*/
import "C"
import (
	"fmt"
	"math"
	"slices"
	"strings"
	"sync"
)

const (
	maxGamepads   = C.GUI_GAMEPADS
	stickDeadzone = 7849.0 / 32767 // XInput's recommended value for the left stick
)

// padButtons follows the order of the GUI_PAD_* bits.
var padButtons = [...]string{
	"a", "b", "x", "y", "lb", "rb", "lt", "rt", "back", "start", "ls", "rs", "up", "down", "left", "right",
}

type padState struct {
	connected      bool
	buttons        uint32
	lx, ly, rx, ry float64
	lt, rt         float64
}

var pads = struct {
	sync.Mutex
	focused bool
	state   [maxGamepads]padState
	blocked [maxGamepads]uint32 // held while unfocused; ignored until released
	applied [maxGamepads]uint32 // buttons already turned into key presses
}{}

// padKeys holds the Key of each button, built once so Key does not allocate per frame.
var padKeys = func() (keys [maxGamepads][len(padButtons)]string) {
	for i := range keys {
		for b, name := range padButtons {
			keys[i][b] = fmt.Sprintf("pad%d:%s", i, name)
		}
	}
	return keys
}()

func resetGamepads() {
	pads.Lock()
	pads.focused = false
	clear(pads.state[:])
	clear(pads.blocked[:])
	clear(pads.applied[:])
	pads.Unlock()
}

// applyPadLocked presses and releases the keys of pad i; pads must be locked.
func applyPadLocked(i int) {
	var buttons uint32
	if pads.focused {
		buttons = pads.state[i].buttons &^ pads.blocked[i]
	}
	changed := buttons ^ pads.applied[i]
	pads.applied[i] = buttons
	if changed == 0 {
		return
	}
	keys.Lock()
	defer keys.Unlock()
	for b := range padButtons {
		if changed&(1<<b) != 0 {
			setKeyLocked(padKeys[i][b], buttons&(1<<b) != 0)
		}
	}
}

func padChanged(i int, s padState) {
	if i < 0 || i >= maxGamepads {
		return
	}
	pads.Lock()
	defer pads.Unlock()
	pads.state[i] = s
	pads.blocked[i] &= s.buttons
	applyPadLocked(i)
}

func padFocus(focused bool) {
	pads.Lock()
	defer pads.Unlock()
	if pads.focused == focused {
		return
	}
	pads.focused = focused
	for i := range pads.state {
		if focused {
			pads.blocked[i] = pads.state[i].buttons
		}
		applyPadLocked(i)
	}
}

//export guiGamepad
func guiGamepad(index C.int32_t, s *C.GamepadState) {
	padChanged(int(index), padState{
		connected: bool(s.connected),
		buttons:   uint32(s.buttons),
		lx:        float64(s.lx),
		ly:        float64(s.ly),
		rx:        float64(s.rx),
		ry:        float64(s.ry),
		lt:        float64(s.lt),
		rt:        float64(s.rt),
	})
}

//export guiGamepadFocus
func guiGamepadFocus(focused C.bool) {
	padFocus(bool(focused))
}

// Gamepad is a game controller, polled like the keyboard. Every button is released and the sticks
// and triggers read zero when the window loses focus; a button still held when it comes back only
// counts after being pressed again.
// Windows reads Xbox compatible controllers (XInput); Linux reads them through evdev.
type Gamepad struct {
	index int
}

// Gamepad returns the controller in a slot, from 0 to 3. It may be connected or not.
func (a *App) Gamepad(index int) Gamepad {
	if index < 0 || index >= maxGamepads {
		panic(fmt.Sprintf("gui: Gamepad: o índice %d não existe (use 0 a %d)", index, maxGamepads-1))
	}
	return Gamepad{index}
}

// Connected reports whether there is a controller in this slot.
func (g Gamepad) Connected() bool {
	pads.Lock()
	defer pads.Unlock()
	return pads.state[g.index].connected
}

// Key returns a button: "a", "b", "x", "y" (Xbox positions), "lb", "rb", "lt", "rt" (triggers as
// buttons), "back", "start", "ls", "rs" (stick clicks), "up", "down", "left" or "right" (d-pad).
// It panics on any other name.
func (g Gamepad) Key(name string) Key {
	b := slices.Index(padButtons[:], strings.ToLower(name))
	if b < 0 {
		panic(fmt.Sprintf("gui: Gamepad.Key: o botão %q não existe", name))
	}
	return Key{padKeys[g.index][b]}
}

// LeftStick returns the left stick from -1 to 1. Right and down are positive, as with the mouse.
func (g Gamepad) LeftStick() (x, y float64) {
	s := g.input()
	return deadzone(s.lx, s.ly)
}

// RightStick returns the right stick, like LeftStick.
func (g Gamepad) RightStick() (x, y float64) {
	s := g.input()
	return deadzone(s.rx, s.ry)
}

// Triggers returns how far each trigger is pulled, from 0 to 1.
func (g Gamepad) Triggers() (left, right float64) {
	s := g.input()
	return s.lt, s.rt
}

// input is the state of the pad, or nothing while the window is not focused.
func (g Gamepad) input() padState {
	pads.Lock()
	defer pads.Unlock()
	if !pads.focused {
		return padState{}
	}
	return pads.state[g.index]
}

// deadzone zeroes the drift of a resting stick and rescales the rest to a length of at most 1.
func deadzone(x, y float64) (float64, float64) {
	length := math.Hypot(x, y)
	if length <= stickDeadzone {
		return 0, 0
	}
	scale := min((length-stickDeadzone)/(1-stickDeadzone), 1) / length
	return x * scale, y * scale
}
