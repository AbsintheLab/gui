//go:build amd64 && linux

package sysobench

import "testing"

var sink int

func TestLeaf(t *testing.T) {
	if cadd(2, 3) != 5 {
		t.Fatal("add")
	}
	b := make([]uint32, 64)
	cfill(&b[0], len(b), 7)
	for _, v := range b {
		if v != 7 {
			t.Fatal("fill")
		}
	}
}

func BenchmarkCAdd(b *testing.B) {
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		sink = cadd(i, 1)
	}
}

func BenchmarkCFill1K(b *testing.B) {
	buf := make([]uint32, 1024)
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		cfill(&buf[0], len(buf), uint32(i))
	}
}
