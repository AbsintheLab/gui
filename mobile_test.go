package gui

import (
	"testing"
	"unsafe"
)

func TestMobileStyles(t *testing.T) {
	a := New()
	a.Div(&Styles{
		Width:           300,
		BackgroundColor: "#111",
		Hover:           &Styles{BackgroundColor: "#222"},
		Mobile:          &Styles{Width: Percent(100), Hover: &Styles{BackgroundColor: "#333"}},
	})
	a.Div(&Styles{Width: 200})
	m, err := a.mount()
	if err != nil {
		t.Fatal(err)
	}
	defer m.free()
	e := m.root
	if !e.has_mobile || !e.has_hover {
		t.Fatalf("has_mobile %v, has_hover %v", e.has_mobile, e.has_hover)
	}
	if e.style.width != 300 || e.mobile.width != -100 {
		t.Fatalf("widths %v / %v", e.style.width, e.mobile.width)
	}
	if e.hover.background_color != 0x222222ff || e.mobile_hover.background_color != 0x333333ff {
		t.Fatalf("hover colors %x / %x", e.hover.background_color, e.mobile_hover.background_color)
	}
	if e.mobile.background_color != 0x111111ff || e.mobile_hover.width != -100 {
		t.Fatal("mobile must inherit the desktop style")
	}
	if unsafe.Slice(m.root, 2)[1].has_mobile {
		t.Fatal("element without Mobile marked as mobile")
	}
}

func TestDisplayNone(t *testing.T) {
	a := New()
	a.Div(&Styles{Mobile: &Styles{Display: "none"}})
	m, err := a.mount()
	if err != nil {
		t.Fatal(err)
	}
	defer m.free()
	if m.root.mobile.display != _Ciconst_DISPLAY_NONE || m.root.style.display != _Ciconst_DISPLAY_BLOCK {
		t.Fatalf("display %v / %v", m.root.style.display, m.root.mobile.display)
	}
}

func TestAddAfterMountRebuilds(t *testing.T) {
	a := New()
	a.Page("/", func(c *Container) { c.Div(nil).Text(nil) })
	a.page = "/"
	m, err := a.mount()
	if err != nil {
		t.Fatal(err)
	}
	a.mounted = m
	if stale.Load() {
		t.Fatal("building a page must not ask for a rebuild")
	}
	m2, err := a.mount() // a page function running again while a page is shown
	if err != nil {
		t.Fatal(err)
	}
	m2.free()
	if stale.Load() {
		t.Fatal("remounting must not ask for a rebuild")
	}
	a.pageRoot.Text(nil).SetText("added")
	if !stale.Load() {
		t.Fatal("an element added after the mount must ask for a rebuild")
	}
	stale.Store(false)
	if a.pageRoot.Clear(); !stale.Load() || len(a.pageRoot.nodes) != 0 {
		t.Fatal("Clear must empty the container and ask for a rebuild")
	}
	m.free()
}

func BenchmarkMount2000Texts(b *testing.B) {
	a := New()
	list := a.Div(nil)
	for i := 0; i < 2000; i++ {
		list.Text(&Styles{Display: "block"}).SetText("row")
	}
	b.ReportAllocs()
	for b.Loop() {
		m, err := a.mount()
		if err != nil {
			b.Fatal(err)
		}
		m.free()
	}
}
