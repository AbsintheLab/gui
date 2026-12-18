package gui

import (
	"math"
	"strconv"
	"testing"
	"time"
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

func TestRefreshLiveSetters(t *testing.T) {
	l := newLoop()
	b := &Buttons{Text: "a", shown: "a"}
	in := &Inputs{}
	l.buttons = append(l.buttons, b)
	l.inputs = append(l.inputs, in)
	b.SetText("b")
	in.SetValue("x")
	l.refresh()
	if b.shown != "b" || in.shown != "x" {
		t.Fatalf("shown = %q, %q", b.shown, in.shown)
	}
	if len(l.batch) == 0 {
		t.Fatal("empty batch")
	}
}

type celsius float64

func TestBindNamedKind(t *testing.T) {
	c := celsius(1.5)
	txt := (&Texts{}).Bind(&c)
	if s, ok := txt.current(); !ok || s != "1.5" {
		t.Fatalf("got %q %v", s, ok)
	}
	if _, ok := txt.current(); ok {
		t.Fatal("unchanged reported changed")
	}
	c = 2
	if s, ok := txt.current(); !ok || s != "2" {
		t.Fatalf("got %q %v", s, ok)
	}
}

func BenchmarkNamedBindUnchanged(b *testing.B) {
	c := celsius(1.5)
	txt := (&Texts{}).Bind(&c)
	txt.current()
	b.ReportAllocs()
	for b.Loop() {
		txt.current()
	}
}

func TestLoopSurvivesPanic(t *testing.T) {
	l := newLoop()
	go l.run()
	defer func() { close(l.stop); <-l.done }()
	ran := make(chan struct{})
	l.post(func() { panic("boom") })
	l.post(func() { close(ran) })
	select {
	case <-ran:
	case <-time.After(2 * time.Second):
		t.Fatal("loop died after panic")
	}
}

func TestKickRefreshesOutsideLoop(t *testing.T) {
	l := newLoop()
	txt := &Texts{}
	l.texts = append(l.texts, txt)
	running.Store(l)
	defer running.Store(nil)
	go l.run()
	txt.SetText("a")
	deadline := time.Now().Add(2 * time.Second)
	for time.Now().Before(deadline) {
		txt.mu.Lock()
		s := txt.shown
		txt.mu.Unlock()
		if s == "a" {
			break
		}
		time.Sleep(time.Millisecond)
	}
	close(l.stop)
	<-l.done
	if txt.shown != "a" {
		t.Fatalf("shown = %q, want %q", txt.shown, "a")
	}
}
