package cbbench

import "testing"

func BenchmarkCgoCallback(b *testing.B) {
	b.ReportAllocs()
	for b.Loop() {
		Fire(64)
	}
	b.ReportMetric(float64(b.Elapsed().Nanoseconds())/float64(b.N)/64, "ns/event")
}
