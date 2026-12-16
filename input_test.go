package gui

import "testing"

func TestKeyNames(t *testing.T) {
	app := &App{}
	for _, name := range []string{"w", "W", "1", ",", "ç", "space", "F1", "f12", "delete", "pageup", "mouseleft"} {
		app.Key(name)
	}
	for _, name := range []string{"", " ", "spcae", "f13", "control", "\n"} {
		func() {
			defer func() {
				if recover() == nil {
					t.Errorf("Key(%q) não deu panic", name)
				}
			}()
			app.Key(name)
		}()
	}
}

func TestBindNilPointerPanics(t *testing.T) {
	defer func() {
		if recover() == nil {
			t.Fatal("expected panic")
		}
	}()
	var p *int
	(&Texts{}).Bind(p)
}
