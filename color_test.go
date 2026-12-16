package gui

import "testing"

func TestParseColor(t *testing.T) {
	for in, want := range map[string]uint32{"#fff": 0xffffffff, "#f008": 0xff000088, "#102030": 0x102030ff, "#10203040": 0x10203040, "White": 0xffffffff, "transparent": 0} {
		if got, err := parseColor("c", in); err != nil || got != want {
			t.Errorf("%q: %x %v", in, got, err)
		}
	}
	if _, err := parseColor("c", "rgb(1)"); err == nil {
		t.Error("want error")
	}
}

func BenchmarkParseColor(b *testing.B) {
	b.ReportAllocs()
	for i := 0; i < b.N; i++ {
		parseColor("c", "#abc")
	}
}
