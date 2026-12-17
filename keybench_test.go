package gui

import "testing"

func BenchmarkKeyLookup(b *testing.B) {
	a := &App{}
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		_ = a.Key("W")
	}
}

func BenchmarkKeyPressed(b *testing.B) {
	k := (&App{}).Key("w")
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		_ = k.Pressed()
	}
}
