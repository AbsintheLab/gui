package gui

import (
	"image"
	"image/color"
	"runtime"
	"testing"
	"time"
	"unsafe"
)

func elementAt(m *mounter, i int) *_Ctype_Element {
	return &unsafe.Slice(m.root, i+1)[i]
}

func TestImage(t *testing.T) {
	a := New()
	img := image.NewNRGBA(image.Rect(5, 5, 7, 6)) // 2x1, not at the origin
	img.SetNRGBA(5, 5, color.NRGBA{255, 0, 100, 128})
	one := a.Image(nil).SetImage(img)
	a.Image(nil).SetImage(img)
	a.Image(nil).SetImage(nil)
	m, err := a.mount()
	if err != nil {
		t.Fatal(err)
	}
	c := elementAt(m, 0).image
	want := [8]uint8{128, 0, 50, 128} // premultiplied
	if runtime.GOOS == "windows" || runtime.GOOS == "linux" {
		want[0], want[2] = want[2], want[0]
	}
	if got := *(*[8]uint8)(unsafe.Pointer(c.pixels)); c.width != 2 || c.height != 1 || got != want {
		t.Fatalf("%v x %v: %v, want %v", c.width, c.height, got, want)
	}
	if elementAt(m, 1).image != c || elementAt(m, 2).image != nil {
		t.Fatal("the same image must share a copy, and nil must show nothing")
	}

	img.SetNRGBA(5, 5, color.NRGBA{A: 255})
	one.SetImage(img)
	m2, err := a.mount()
	if err != nil {
		t.Fatal(err)
	}
	if again := elementAt(m2, 0).image; again == c || *(*[4]uint8)(unsafe.Pointer(again.pixels)) != [4]uint8{3: 255} {
		t.Fatal("a second SetImage must show what was drawn since")
	}
	m.free()
	m2.free()

	// A picture that nothing shows is forgotten.
	a = nil
	for range 100 {
		runtime.GC()
		pictures.Lock()
		left := len(pictures.at)
		pictures.Unlock()
		if left == 0 {
			return
		}
		time.Sleep(time.Millisecond)
	}
	t.Fatal("pictures are kept forever")
}
