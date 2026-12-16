package gui

import "testing"

func BenchmarkRefreshUnchanged(b *testing.B) {
	l := newLoop()
	counts := make([]int, 1000)
	for i := range counts {
		t := (&Texts{}).Bind(&counts[i])
		l.texts = append(l.texts, t)
		t.current()
	}
	b.ReportAllocs()
	for b.Loop() {
		l.refresh()
	}
}
