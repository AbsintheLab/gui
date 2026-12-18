package gui

import "testing"

func BenchmarkLookup(b *testing.B) {
	id := register(func() {})
	b.Cleanup(func() { unregisterCallback(id) })
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		if lookup(id) == nil {
			b.Fatal("nil")
		}
	}
}

func TestRegisterLookup(t *testing.T) {
	a := register(1)
	b := register("x")
	if lookup(a) != 1 || lookup(b) != "x" {
		t.Fatal("lookup")
	}
	unregisterCallback(a)
	if lookup(a) != nil || lookup(b) != "x" {
		t.Fatal("after unregister")
	}
	unregisterCallback(b)
	if lookup(0) != nil || lookup(1<<20) != nil {
		t.Fatal("out of range")
	}
}
