package gui

import "testing"

func TestCloseBeforeStartReturns(t *testing.T) {
	a := New()
	a.Close()
	done := make(chan struct{})
	go func() { a.Start(); close(done) }()
	<-done
	if closeEarly.Load() {
		t.Fatal("closeEarly not cleared")
	}
}
