package gui

import "testing"

func TestFontInheritance(t *testing.T) {
	a := New().SetStyle(&Styles{FontSize: 18, Mobile: &Styles{FontSize: 22, Color: "#111"}})
	d := a.Div(&Styles{FontWeight: 700})
	d.Text(&Styles{Hover: &Styles{FontWeight: 300}})
	a.Div(&Styles{FontSize: 30, Mobile: &Styles{FontSize: 12}}).Text(nil)
	m, err := a.mount()
	if err != nil {
		t.Fatal(err)
	}
	defer m.free()
	text := m.root.children
	if text.style.font_size != 18 || text.style.font_weight != 700 || text.has_mobile != true {
		t.Fatalf("size %v, weight %v, mobile %v", text.style.font_size, text.style.font_weight, text.has_mobile)
	}
	if text.hover.font_size != 18 || text.hover.font_weight != 300 {
		t.Fatalf("hover: size %v, weight %v", text.hover.font_size, text.hover.font_weight)
	}
	if text.mobile.font_size != 22 || text.mobile.font_weight != 700 || text.mobile_hover.font_weight != 300 ||
		text.style.color != 0x000000ff || text.mobile.color != 0x111111ff {
		t.Fatalf("mobile: %+v", text.mobile)
	}
	if own := elementAt(m, 1).children; own.style.font_size != 30 || own.mobile.font_size != 12 {
		t.Fatalf("sizes %v / %v", own.style.font_size, own.mobile.font_size)
	}

	for _, bad := range []Styles{{FontSize: -1}, {FontWeight: 50}, {FontWeight: 1000}} {
		func() {
			defer func() {
				if recover() == nil {
					t.Errorf("%+v did not panic", bad)
				}
			}()
			a.Text(&bad)
		}()
	}
}
