package gui

/*
#include <stdlib.h>
#include "types/images.h"
*/
import "C"
import (
	"image"
	"image/draw"
	"reflect"
	"runtime"
	"sync"
	"unsafe"
	"weak"
)

// picture is an image as the engine takes it. The pixels are Go memory, so the collector counts them;
// a mount pins them while the window may draw them.
type picture struct {
	of  image.Image
	pix []uint8
	c   *C.Image
}

// pictures finds the copy that other elements already have of an image, by its address.
var pictures = struct {
	sync.Mutex
	at map[uintptr]weak.Pointer[picture]
}{at: map[uintptr]weak.Pointer[picture]{}}

// newPicture copies img, or shares the copy another element has unless again.
func newPicture(img image.Image, again bool) *picture {
	if img == nil || img.Bounds().Empty() {
		return nil
	}
	var at uintptr // 0 for an image that is not a pointer, which is not shared
	if v := reflect.ValueOf(img); v.Kind() == reflect.Pointer {
		at = v.Pointer()
	}
	if at != 0 && !again {
		pictures.Lock()
		p := pictures.at[at].Value()
		pictures.Unlock()
		if p != nil && p.of == img {
			return p
		}
	}

	to := image.NewRGBA(image.Rectangle{Max: img.Bounds().Size()})
	draw.Draw(to, to.Rect, img, img.Bounds().Min, draw.Src)
	if runtime.GOOS == "windows" || runtime.GOOS == "linux" { // they want BGRA
		for i := 0; i < len(to.Pix); i += 4 {
			to.Pix[i], to.Pix[i+2] = to.Pix[i+2], to.Pix[i]
		}
	}
	c := (*C.Image)(C.calloc(1, C.sizeof_Image))
	c.width, c.height = C.int32_t(to.Rect.Dx()), C.int32_t(to.Rect.Dy())

	p := &picture{img, to.Pix, c}
	self := weak.Make(p)
	if at != 0 {
		pictures.Lock()
		pictures.at[at] = self
		pictures.Unlock()
	}
	runtime.AddCleanup(p, func(c *C.Image) {
		C.free(unsafe.Pointer(c))
		pictures.Lock()
		if pictures.at[at] == self {
			delete(pictures.at, at)
		}
		pictures.Unlock()
	}, c)
	return p
}

// mount gives the engine the picture until m is freed.
func (p *picture) mount(m *mounter) *C.Image {
	m.pin.Pin(p)
	m.pin.Pin(&p.pix[0])
	if p.c.pixels == nil {
		p.c.pixels = (*C.uint8_t)(&p.pix[0])
	}
	return p.c
}
