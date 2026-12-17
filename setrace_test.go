package gui

import "testing"

func TestSetTextRace(t *testing.T) {
	x, b := &Texts{}, &Buttons{}
	done := make(chan bool)
	go func() {
		for i := 0; i < 1000; i++ {
			x.SetText("a")
			b.SetText("b")
		}
		close(done)
	}()
	for i := 0; i < 1000; i++ {
		x.current()
		b.mu.Lock()
		b.shown = b.Text
		b.mu.Unlock()
	}
	<-done
}
