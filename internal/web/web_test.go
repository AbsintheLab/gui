package web

import (
	"slices"
	"sync"
	"testing"
)

type sent struct {
	id  uint64
	op  int32
	arg string
}

func record(t *testing.T) *[]sent {
	var mu sync.Mutex
	got := &[]sent{}
	OnCommand = func(id uint64, op int32, arg string) {
		mu.Lock()
		*got = append(*got, sent{id, op, arg})
		mu.Unlock()
	}
	t.Cleanup(func() { OnCommand = nil })
	return got
}

func TestNormalizeURL(t *testing.T) {
	cases := map[string]string{
		"":                           "",
		"exemplo.com":                "https://exemplo.com",
		"  exemplo.com/a?b=1#c ":     "https://exemplo.com/a?b=1#c",
		"http://exemplo.com":         "http://exemplo.com",
		"https://exemplo.com/x":      "https://exemplo.com/x",
		"localhost":                  "http://localhost",
		"localhost:8080/app":         "http://localhost:8080/app",
		"127.0.0.1:3000":             "http://127.0.0.1:3000",
		"[::1]:9000/x":               "http://[::1]:9000/x",
		"about:blank":                "about:blank",
		"ABOUT:blank":                "ABOUT:blank",
		"data:text/html,<p>x</p>":    "data:text/html,<p>x</p>",
		"file:///C:/x.html":          "file:///C:/x.html",
		"mailto:a@b.com":             "mailto:a@b.com",
		"tel:+5511":                  "tel:+5511",
		"blob:https://a/b":           "blob:https://a/b",
		"exemplo.com:8443":           "https://exemplo.com:8443",
		"ftp://exemplo.com/x":        "ftp://exemplo.com/x",
		"sub.localhost.exemplo.com/": "https://sub.localhost.exemplo.com/",
	}
	for in, want := range cases {
		if got := normalizeURL(in); got != want {
			t.Errorf("normalizeURL(%q) = %q, want %q", in, got, want)
		}
	}
}

func TestVersionAndMount(t *testing.T) {
	v := New("exemplo.com", nil)
	defer v.Close()
	s, ok := Mount(v)
	if !ok || s.Version != 0 || s.URL != "https://exemplo.com" || s.Bridge != "" || s.ID != v.id {
		t.Fatalf("first mount: %+v %v", s, ok)
	}
	v.SetURL("localhost:1/a")
	v.AddScript("a()")
	v.OnMessage(func(string) {})
	s, _ = Mount(v)
	if s.Version != 3 || s.URL != "http://localhost:1/a" || !slices.Equal(s.Scripts, []string{"a()"}) || s.Bridge == "" {
		t.Fatalf("second mount: %+v", s)
	}
	v.SetHTML("<p>")
	s, _ = Mount(v)
	if s.HTML != "<p>" || s.URL != "" || s.Version != 4 {
		t.Fatalf("html mount: %+v", s)
	}
}

func TestCreatedReplay(t *testing.T) {
	got := record(t)
	v := New("a.com", &Options{Allow: []string{"a.com"}})
	defer v.Close()
	s, _ := Mount(v)

	v.SetURL("b.com")
	v.AddScript("s1()")
	v.OnMessage(func(string) {})
	*got = (*got)[:0]

	Handle(v.id, EventCreated, "0")
	if s.Version != 0 {
		t.Fatal("setup")
	}
	want := []sent{
		{v.id, OpBridge, bridgeScript},
		{v.id, OpAddScript, "s1()"},
		{v.id, OpLoadURL, "https://b.com"},
	}
	if !slices.Equal(*got, want) {
		t.Fatalf("replay = %+v\nwant %+v", *got, want)
	}

	*got = (*got)[:0]
	Handle(v.id, EventCreated, "3")
	if len(*got) != 0 {
		t.Fatalf("matching version replayed: %+v", *got)
	}
	Handle(v.id, EventCreated, "garbage")
	if len(*got) == 0 {
		t.Fatal("garbage version should replay")
	}
}

func TestReplayHTML(t *testing.T) {
	got := record(t)
	v := New("a.com", nil)
	defer v.Close()
	v.SetHTML("<b>x</b>")
	*got = (*got)[:0]
	Handle(v.id, EventCreated, "0")
	if !slices.Equal(*got, []sent{{v.id, OpLoadHTML, "<b>x</b>"}}) {
		t.Fatalf("got %+v", *got)
	}
}

func TestBridgeOnce(t *testing.T) {
	got := record(t)
	v := New("a.com", nil)
	defer v.Close()
	v.OnMessage(func(string) {})
	v.OnMessage(nil)
	v.OnMessage(func(string) {})
	n := 0
	for _, c := range *got {
		if c.op == OpBridge {
			n++
		}
	}
	if n != 1 {
		t.Fatalf("bridge sent %d times", n)
	}
	s, _ := Mount(v)
	if s.Bridge == "" {
		t.Fatal("bridge missing from spec")
	}
}

func TestClosed(t *testing.T) {
	got := record(t)
	v := New("a.com", nil)
	v.Close()
	v.Close()
	v.SetURL("b.com")
	v.Eval("x")
	v.Send("m")
	v.Reload()
	if !slices.Equal(*got, []sent{{v.id, OpClose, ""}}) {
		t.Fatalf("got %+v", *got)
	}
	if _, ok := Mount(v); ok {
		t.Fatal("closed view mounted")
	}
	Handle(v.id, EventURL, "https://x") // unknown id: ignored
}

func TestHandleEvents(t *testing.T) {
	record(t)
	v := New("a.com", nil)
	defer v.Close()
	var urls, msgs []string
	v.OnNavigate(func(u string) { urls = append(urls, u) })

	Handle(v.id, EventMessage, "dropped") // no OnMessage yet
	v.OnMessage(func(m string) { msgs = append(msgs, m) })
	Handle(v.id, EventMessage, "kept")
	v.SetHTML("<p>")
	Handle(v.id, EventURL, "https://x/y")
	if v.URL() != "https://x/y" || !slices.Equal(urls, []string{"https://x/y"}) || !slices.Equal(msgs, []string{"kept"}) {
		t.Fatalf("url=%q urls=%v msgs=%v", v.URL(), urls, msgs)
	}
	s, _ := Mount(v)
	if s.HTML != "" || s.URL != "https://x/y" {
		t.Fatalf("spec after navigation: %+v", s)
	}
}

func TestSendEscapes(t *testing.T) {
	got := record(t)
	v := New("a.com", nil)
	defer v.Close()
	v.Send(`a"b</script>\`)
	want := sent{v.id, OpEval, `window.gui&&window.gui.recv("a\"b\u003c/script\u003e\\")`}
	if len(*got) != 1 || (*got)[0] != want {
		t.Fatalf("got %+v", *got)
	}
}

func TestOptionsCloned(t *testing.T) {
	allow := []string{"a.com"}
	v := New("a.com", &Options{Allow: allow})
	defer v.Close()
	allow[0] = "evil.com"
	s, _ := Mount(v)
	if s.Options.Allow[0] != "a.com" {
		t.Fatal("allow list aliased")
	}
}

func TestConcurrent(t *testing.T) {
	record(t)
	v := New("a.com", nil)
	defer v.Close()
	var wg sync.WaitGroup
	for i := 0; i < 8; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			for j := 0; j < 200; j++ {
				v.SetURL("b.com")
				v.AddScript("x")
				v.OnMessage(func(string) {})
				Mount(v)
				Handle(v.id, EventCreated, "1")
				Handle(v.id, EventURL, "https://c")
				Handle(v.id, EventMessage, "m")
				v.URL()
				v.Send("s")
			}
		}()
	}
	wg.Wait()
}
