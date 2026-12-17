package gui

import "testing"

func BenchmarkFrameTick(b *testing.B) {
	l := newLoop()
	f := &frameFunc{fn: func(float64) {}}
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		f.tick(l)
		l.mu.Lock()
		fn := l.queue[0]
		l.queue = l.queue[:0]
		l.mu.Unlock()
		fn()
	}
}

func TestFramePanicDisables(t *testing.T) {
	l := newLoop()
	n := 0
	f := &frameFunc{fn: func(float64) { n++; panic("x") }}
	f.tick(l)
	l.mu.Lock()
	fn := l.queue[0]
	l.queue = l.queue[:0]
	l.mu.Unlock()
	fn()
	f.tick(l)
	l.mu.Lock()
	q := len(l.queue)
	l.mu.Unlock()
	if n != 1 || q != 0 {
		t.Fatal(n, q)
	}
}
