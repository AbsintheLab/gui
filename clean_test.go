package gui

import "testing"

func TestClean(t *testing.T) {
	if clean("ok") != "ok" {
		t.Fatal("valid changed")
	}
	if got := clean("a\x00b\xff"); got != "ab\uFFFD" {
		t.Fatalf("got %q", got)
	}
	if n := testing.AllocsPerRun(100, func() { _ = clean("hello") }); n != 0 {
		t.Fatalf("allocs %v", n)
	}
}
