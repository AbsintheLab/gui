package scene

import "testing"

func TestRemovedInstanceSendsNothing(t *testing.T) {
	n := 0
	OnInstance = func(uint64, int32, [3]float32, int32) { n++ }
	defer func() { OnInstance = nil }()
	i := &Instance{id: 1, animation: -1}
	i.Place(1, 2, 3)
	i.Remove()
	i.Place(4, 5, 6)
	if n != 2 || i.position != [3]float32{4, 5, 6} {
		t.Fatal(n, i.position)
	}
}

func BenchmarkInstancePlace(b *testing.B) {
	OnInstance = func(uint64, int32, [3]float32, int32) {}
	defer func() { OnInstance = nil }()
	i := &Instance{id: 1, animation: -1}
	b.ReportAllocs()
	for n := 0; n < b.N; n++ {
		i.Place(1, 2, 3)
	}
}
