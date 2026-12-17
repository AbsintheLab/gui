package gui

import (
	"testing"
	"time"
)

func TestEveryBounds(t *testing.T) {
	a := &App{}
	if got := a.Async(func() {}).Every(0); got.Ticks != nil {
		t.Fatal("Every(0) must not repeat")
	}
	if got := a.Async(func() {}).Every(time.Nanosecond); *got.Ticks != time.Millisecond {
		t.Fatal("Every must floor at 1ms")
	}
}
