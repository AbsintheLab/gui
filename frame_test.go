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
