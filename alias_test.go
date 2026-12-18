package gui

import "testing"

func TestKeyAliases(t *testing.T) {
	a := &App{}
	for in, want := range map[string]string{"Return": "enter", "ESC": "escape", "Control": "ctrl", "comma": ",", "kp_enter": "enter", "W": "w", "backslash": "\\"} {
		if got := a.Key(in).name; got != want {
			t.Fatalf("%s: %s != %s", in, got, want)
		}
	}
}
