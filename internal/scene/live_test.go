package scene

import "testing"

func TestLiveDropsRemoved(t *testing.T) {
	a, b := &Instance{id: 1}, &Instance{id: 2}
	a.removed = true
	got := Live([]Object{a, b, NewCamera()})
	if len(got) != 2 || got[0] != Object(b) {
		t.Fatalf("Live = %v", got)
	}
}
