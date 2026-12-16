package gui

import (
	"math"
	"strconv"
	"testing"
)

func TestRefreshAfterBatch(t *testing.T) {
	l := newLoop()
	count := 0
	txt := (&Texts{}).Bind(&count)
	l.texts = append(l.texts, txt)
	txt.current()
	go l.run()
	done := make(chan struct{})
	l.post(func() { count++ })
	l.post(func() { count++ })
	l.post(func() { close(done) })
	<-done
	close(l.stop)
	<-l.done
	if txt.shown != "2" {
		t.Fatalf("shown = %q, want %q", txt.shown, "2")
	}
}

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

func BenchmarkRefreshUnchangedSmallInts(b *testing.B) {
	l := newLoop()
	vals := make([]uint8, 1000)
	for i := range vals {
		t := (&Texts{}).Bind(&vals[i])
		l.texts = append(l.texts, t)
		t.current()
	}
	b.ReportAllocs()
	for b.Loop() {
		l.refresh()
	}
}

func BenchmarkRefreshChanged(b *testing.B) {
	l := newLoop()
	counts := make([]int, 1000)
	for i := range counts {
		t := (&Texts{}).Bind(&counts[i])
		l.texts = append(l.texts, t)
		t.current()
	}
	b.ReportAllocs()
	for b.Loop() {
		for i := range counts {
			counts[i]++
		}
		l.refresh()
	}
}

func TestWatchNaNStable(t *testing.T) {
	v := math.NaN()
	read := watch(&v, func(f float64) string { return strconv.FormatFloat(f, 'g', -1, 64) })
	if _, ch := read(); !ch {
		t.Fatal("first read must report a change")
	}
	if _, ch := read(); ch {
		t.Fatal("NaN must not report a change every read")
	}
}
