package gui

import "testing"

func BenchmarkSetKeyLocked(b *testing.B) {
	resetKeys()
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		keys.Lock()
		setKeyLocked("a", true)
		setKeyLocked("a", false)
		keys.Unlock()
	}
}

func TestValidKeyLockAndSystemNames(t *testing.T) {
	for _, n := range []string{"capslock", "super", "menu", "print", "pause", "numlock", "scrolllock", ",", "a"} {
		if !validKey(n) {
			t.Errorf("validKey(%q) = false", n)
		}
	}
	if validKey("nope") {
		t.Error("validKey(nope) = true")
	}
}
