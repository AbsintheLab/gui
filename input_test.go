package gui

import "testing"

func TestKeyNames(t *testing.T) {
	app := &App{}
	for _, name := range []string{"w", "W", "1", ",", "ç", "space", "F1", "f12", "delete", "pageup", "mouseleft"} {
		app.Key(name)
	}
	for _, name := range []string{"", " ", "spcae", "f13", "foo", "\n"} {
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

func TestOnSubmit(t *testing.T) {
	a := New()
	got := ""
	a.Input(nil).SetValue("hi").OnSubmit(func(v string) { got = v })
	a.Input(nil)
	m, err := a.mount()
	if err != nil {
		t.Fatal(err)
	}
	defer m.free()
	lookup(elementAt(m, 0).input.on_submit).(func())()
	if got != "hi" {
		t.Fatalf("got %q", got)
	}
	if elementAt(m, 1).input.on_submit != 0 {
		t.Fatal("an input without OnSubmit must have none")
	}
}
