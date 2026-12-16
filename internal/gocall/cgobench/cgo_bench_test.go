package cgobench

import "testing"

var sink int

func BenchmarkCgoCall(b *testing.B) {
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		sink = cgoAdd(i, 1)
	}
}
