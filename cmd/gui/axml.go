package main

import (
	"bytes"
	"encoding/binary"
	"sort"
	"unicode/utf16"
)

// Android reads its XML files compiled. This writes that format, documented in AOSP's
// ResourceTypes.h, for the few files an app needs.

const androidNS = "http://schemas.android.com/apk/res/android"

// The ids of the attributes used, from android.R.attr.
var attrIDs = map[string]uint32{
	"theme":                        0x01010000,
	"label":                        0x01010001,
	"icon":                         0x01010002,
	"name":                         0x01010003,
	"exported":                     0x01010010,
	"launchMode":                   0x0101001d,
	"screenOrientation":            0x0101001e,
	"configChanges":                0x0101001f,
	"value":                        0x01010024,
	"windowBackground":             0x01010054,
	"drawable":                     0x01010199,
	"minSdkVersion":                0x0101020c,
	"versionCode":                  0x0101021b,
	"versionName":                  0x0101021c,
	"windowSoftInputMode":          0x0101022b,
	"targetSdkVersion":             0x01010270,
	"required":                     0x0101028e,
	"supportsRtl":                  0x010103af,
	"banner":                       0x010103f2,
	"extractNativeLibs":            0x010104ea,
	"resizeableActivity":           0x010104f6,
	"networkSecurityConfig":        0x01010527,
	"roundIcon":                    0x0101052c,
	"windowSplashScreenBackground": 0x0101062c,
	"enableOnBackInvokedCallback":  0x0101066c,
}

const (
	typeReference = 0x01
	typeString    = 0x03
	typeInt       = 0x10
	typeHex       = 0x11
	typeBool      = 0x12
	typeColor     = 0x1c
)

// A value is a string, bool, int or one of these.
type (
	reference uint32
	hex       uint32
	rgb       uint32 // 0xAARRGGBB
)

type attr struct {
	name  string // with an id in attrIDs, in the android namespace; or without either
	value any
}

type node struct {
	name  string
	attrs []attr
	kids  []*node
	text  string
}

func el(name string, attrs []attr, kids ...*node) *node {
	return &node{name: name, attrs: attrs, kids: kids}
}

type stringPool struct {
	list  []string
	index map[string]uint32
}

func (p *stringPool) add(s string) uint32 {
	if i, ok := p.index[s]; ok {
		return i
	}
	if p.index == nil {
		p.index = map[string]uint32{}
	}
	i := uint32(len(p.list))
	p.list = append(p.list, s)
	p.index[s] = i
	return i
}

type writer struct{ bytes.Buffer }

func (w *writer) u8(v ...uint8) { w.Write(v) }

func (w *writer) u16(v ...uint16) {
	for _, x := range v {
		w.Write(binary.LittleEndian.AppendUint16(nil, x))
	}
}

func (w *writer) u32(v ...uint32) {
	for _, x := range v {
		w.Write(binary.LittleEndian.AppendUint32(nil, x))
	}
}

func (w *writer) align() {
	for w.Len()%4 != 0 {
		w.WriteByte(0)
	}
}

// chunk writes a chunk: its header, with fields after the common 8 bytes, and body.
func (w *writer) chunk(kind uint16, fields, body []byte) {
	w.u16(kind, uint16(8+len(fields)))
	w.u32(uint32(8 + len(fields) + len(body)))
	w.Write(fields)
	w.Write(body)
}

func (p *stringPool) chunk() []byte {
	var offsets, data, fields, out writer
	for _, s := range p.list {
		offsets.u32(uint32(data.Len()))
		units := utf16.Encode([]rune(s))
		data.u16(uint16(len(units))) // none here reaches 0x8000 units
		data.u16(units...)
		data.u16(0)
	}
	data.align()
	fields.u32(uint32(len(p.list)), 0, 0, uint32(28+offsets.Len()), 0)
	out.chunk(0x0001, fields.Bytes(), append(offsets.Bytes(), data.Bytes()...))
	return out.Bytes()
}

// typed is a value as its type and data; raw is the string's index for a string.
func typed(p *stringPool, v any) (kind uint8, data, raw uint32) {
	raw = 0xFFFFFFFF
	switch v := v.(type) {
	case string:
		raw = p.add(v)
		return typeString, raw, raw
	case bool:
		if v {
			return typeBool, 0xFFFFFFFF, raw
		}
		return typeBool, 0, raw
	case int:
		return typeInt, uint32(v), raw
	case reference:
		return typeReference, uint32(v), raw
	case hex:
		return typeHex, uint32(v), raw
	case rgb:
		return typeColor, uint32(v), raw
	}
	panic("axml: unknown value type")
}

func compileXML(root *node) []byte {
	// The attributes' names come first, so the map from string to id covers only them.
	used := map[string]bool{}
	var walk func(n *node)
	walk = func(n *node) {
		for _, a := range n.attrs {
			if attrIDs[a.name] != 0 {
				used[a.name] = true
			}
		}
		for _, k := range n.kids {
			walk(k)
		}
	}
	walk(root)
	names := make([]string, 0, len(used))
	for name := range used {
		names = append(names, name)
	}
	sort.Slice(names, func(i, j int) bool { return attrIDs[names[i]] < attrIDs[names[j]] })

	const none = 0xFFFFFFFF
	pool := &stringPool{}
	var ids, body writer
	for _, name := range names {
		pool.add(name)
		ids.u32(attrIDs[name])
	}
	prefix, uri := pool.add("android"), pool.add(androidNS)
	line := []byte{1, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF} // line 1, no comment

	var ns writer
	ns.u32(prefix, uri)
	body.chunk(0x0100, line, ns.Bytes())
	var write func(n *node)
	write = func(n *node) {
		// The system looks attributes up in order of id, with those without one at the end.
		attrs := append([]attr(nil), n.attrs...)
		sort.SliceStable(attrs, func(i, j int) bool {
			a, b := attrIDs[attrs[i].name], attrIDs[attrs[j].name]
			return a != 0 && (b == 0 || a < b)
		})
		var e, end writer
		e.u32(none, pool.add(n.name))
		e.u16(20, 20, uint16(len(attrs)), 0, 0, 0)
		for _, a := range attrs {
			space := uint32(none)
			if attrIDs[a.name] != 0 {
				space = uri
			}
			name := pool.add(a.name)
			kind, data, raw := typed(pool, a.value)
			e.u32(space, name, raw)
			e.u16(8)
			e.u8(0, kind)
			e.u32(data)
		}
		body.chunk(0x0102, line, e.Bytes())
		if n.text != "" {
			var t writer
			t.u32(pool.add(n.text))
			t.u16(8)
			t.u8(0, 0)
			t.u32(0)
			body.chunk(0x0104, line, t.Bytes())
		}
		for _, k := range n.kids {
			write(k)
		}
		end.u32(none, pool.add(n.name))
		body.chunk(0x0103, line, end.Bytes())
	}
	write(root)
	body.chunk(0x0101, line, ns.Bytes())

	var idMap, out writer
	idMap.chunk(0x0180, nil, ids.Bytes())
	out.chunk(0x0003, nil, bytes.Join([][]byte{pool.chunk(), idMap.Bytes(), body.Bytes()}, nil))
	return out.Bytes()
}
