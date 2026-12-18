//go:build amd64

package asmbench

import "testing"

var sink int

func BenchmarkAsmCall(b *testing.B) {
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		sink = add(i, 1)
	}
}
