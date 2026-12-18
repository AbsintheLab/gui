package scene

import (
	"testing"
	"unsafe"
)

func TestUnchangedNotSent(t *testing.T) {
	n := 0
	OnCamera = func(uint64, unsafe.Pointer) { n++ }
	OnInstance = func(uint64, int32, [3]float32, int32) { n++ }
	defer func() { OnCamera, OnInstance = nil, nil }()
	c := NewCamera()
	c.Position(1, 2, 3).Position(1, 2, 3).LookAt(0, 0, 0).LookAt(0, 0, 0).Fov(60).Fov(60)
	if n != 3 {
		t.Fatalf("camera sends = %d, want 3", n)
	}
	i := &Instance{id: 1}
	n = 0
	i.Place(1, 1, 1).Place(1, 1, 1).Place(2, 1, 1)
	if n != 2 {
		t.Fatalf("instance sends = %d, want 2", n)
	}
}
