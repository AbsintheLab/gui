package evq

import (
	"math"
	"testing"
)

func TestRoundTrip(t *testing.T) {
	var q Queue
	q.Push(KindClick, 7, 3, 4)
	q.Push(KindKey, 9, 1, 0)
	var got []uint64
	if n := q.Drain(func(k uint32, id uint64, a, b uint32) { got = append(got, id) }); n != 2 || got[0] != 7 || got[1] != 9 {
		t.Fatalf("n=%d got=%v", n, got)
	}
}

func BenchmarkPushDrain(b *testing.B) {
	var q Queue
	sum := uint64(0)
	fn := func(k uint32, id uint64, a, b uint32) { sum += id }
	b.ReportAllocs()
	for b.Loop() {
		for range 64 {
			q.Push(KindMouse, 1, 2, 3)
		}
		q.Drain(fn)
	}
	b.ReportMetric(float64(b.Elapsed().Nanoseconds())/float64(b.N)/64, "ns/event")
}

func TestNegativeFraction(t *testing.T) {
	var q Queue
	q.Push(KindMouse, 1, -2.5, 0.25)
	q.Drain(func(k uint32, id uint64, a, b uint32) {
		if math.Float32frombits(a) != -2.5 || math.Float32frombits(b) != 0.25 {
			t.Fatalf("a=%v b=%v", math.Float32frombits(a), math.Float32frombits(b))
		}
	})
}
