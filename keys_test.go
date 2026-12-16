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
