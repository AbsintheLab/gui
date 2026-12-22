package main

import (
	"bytes"
	"fmt"
	"image"
	"image/color"
	"image/draw"
	"image/png"
	"os"
)

// icons are what Android's launchers show. They cut the icon in a shape of their own, a circle or a
// rounded square, out of two layers of 108 units of which the middle 72 are seen.
type icons struct {
	plain  []byte      // the whole icon, for systems before the layers
	front  []byte      // the layer in front
	back   color.NRGBA // the color of the layer behind it
	banner []byte      // the wide one of a TV
}

// openIcon reads a PNG, or gives the default icon for "".
func openIcon(path string) (*image.NRGBA, error) {
	if path == "" {
		return defaultIcon(), nil
	}
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	img, err := png.Decode(f)
	if err != nil {
		return nil, fmt.Errorf("%s: %w", path, err)
	}
	b := img.Bounds()
	if b.Dx() != b.Dy() {
		return nil, fmt.Errorf("%s: the icon must be square, not %dx%d", path, b.Dx(), b.Dy())
	}
	src := image.NewNRGBA(image.Rect(0, 0, b.Dx(), b.Dy()))
	draw.Draw(src, src.Bounds(), img, b.Min, draw.Src)
	return src, nil
}

// fit says how an icon goes in the shape the system cuts. One that fills its square goes to the edges,
// over a color like its border's; one on a transparent background goes whole inside, over white.
func fit(src *image.NRGBA, whole, inside int) (back color.NRGBA, size int) {
	if back, full := border(src); full {
		return back, whole
	}
	return color.NRGBA{255, 255, 255, 255}, inside
}

// squareIcon is the icon for iOS, which rounds its corners and wants no transparency.
func squareIcon(src *image.NRGBA, size int) []byte {
	back, inner := fit(src, size, size*3/4)
	out := image.NewNRGBA(image.Rect(0, 0, size, size))
	draw.Draw(out, out.Bounds(), image.NewUniform(back), image.Point{}, draw.Src)
	place(out, src, size/2, size/2, inner)
	return encode(out)
}

func loadIcons(path string) (*icons, error) {
	src, err := openIcon(path)
	if err != nil {
		return nil, err
	}
	back, inner := fit(src, 432*72/108, 432*52/108)
	front := image.NewNRGBA(image.Rect(0, 0, 432, 432))
	place(front, src, 216, 216, inner)

	banner := image.NewNRGBA(image.Rect(0, 0, 640, 360))
	draw.Draw(banner, banner.Bounds(), image.NewUniform(back), image.Point{}, draw.Src)
	place(banner, src, 320, 180, 240)

	plain := image.NewNRGBA(image.Rect(0, 0, 192, 192))
	place(plain, src, 96, 96, 192)
	return &icons{encode(plain), encode(front), back, encode(banner)}, nil
}

func encode(img image.Image) []byte {
	var out bytes.Buffer
	png.Encode(&out, img) // a buffer does not fail
	return out.Bytes()
}

// border is the average color around the image, and whether that is opaque.
func border(img *image.NRGBA) (color.NRGBA, bool) {
	size := img.Bounds().Dx()
	var r, g, b, n int
	for i := range size {
		for _, p := range [4]image.Point{{i, 0}, {i, size - 1}, {0, i}, {size - 1, i}} {
			c := img.NRGBAAt(p.X, p.Y)
			if c.A < 250 {
				return color.NRGBA{}, false
			}
			r, g, b, n = r+int(c.R), g+int(c.G), b+int(c.B), n+1
		}
	}
	return color.NRGBA{uint8(r / n), uint8(g / n), uint8(b / n), 255}, true
}

// place draws src over dst with its center at x, y and its sides scaled to size, each pixel the
// average of those it covers.
func place(dst, src *image.NRGBA, x, y, size int) {
	from := src.Bounds().Dx()
	out := image.NewNRGBA(image.Rect(0, 0, size, size))
	for oy := range size {
		y0, y1 := oy*from/size, max((oy+1)*from/size, oy*from/size+1)
		for ox := range size {
			x0, x1 := ox*from/size, max((ox+1)*from/size, ox*from/size+1)
			var r, g, b, a, n int
			for sy := y0; sy < y1; sy++ {
				for sx := x0; sx < x1; sx++ {
					c := src.NRGBAAt(sx, sy)
					r += int(c.R) * int(c.A)
					g += int(c.G) * int(c.A)
					b += int(c.B) * int(c.A)
					a += int(c.A)
					n++
				}
			}
			if a > 0 {
				out.SetNRGBA(ox, oy, color.NRGBA{uint8(r / a), uint8(g / a), uint8(b / a), uint8(a / n)})
			}
		}
	}
	at := image.Rect(x-size/2, y-size/2, x-size/2+size, y-size/2+size)
	draw.Draw(dst, at, out, image.Point{}, draw.Over)
}

// defaultIcon is a small window on blue.
func defaultIcon() *image.NRGBA {
	img := image.NewNRGBA(image.Rect(0, 0, 512, 512))
	fill := func(x0, y0, x1, y1, radius int, c color.NRGBA) {
		for y := y0; y < y1; y++ {
			for x := x0; x < x1; x++ {
				dx := max(x0+radius-x, x-(x1-1-radius), 0)
				dy := max(y0+radius-y, y-(y1-1-radius), 0)
				if dx*dx+dy*dy <= radius*radius {
					img.SetNRGBA(x, y, c)
				}
			}
		}
	}
	blue, white := color.NRGBA{0x25, 0x63, 0xeb, 255}, color.NRGBA{255, 255, 255, 255}
	fill(0, 0, 512, 512, 0, blue)
	fill(120, 142, 392, 370, 28, white)
	fill(144, 206, 368, 346, 12, blue)
	return img
}
