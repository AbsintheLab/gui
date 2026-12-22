package main

import (
	"unicode/utf16"
)

// resources.arsc: the table that gives the app's own resources their ids, as 0x7fTTEEEE.

const packageID = 0x7f

// A resource is an entry of one type, with one value for each configuration it differs in.
type resource struct {
	name   string
	values []resourceValue
}

type resourceValue struct {
	density uint16 // 0 = any
	sdk     uint16 // the first version it is for, 0 = any
	value   any    // as in typed, or a style
}

type style struct {
	parent uint32
	items  []attr
}

type resourceType struct {
	name    string
	entries []resource
}

const anyDensity = 0xFFFE

func resourceID(kind, entry int) reference {
	return reference(packageID<<24 | (kind+1)<<16 | entry)
}

// compileResources writes the table of an app whose types come in the order of their ids.
func compileResources(id string, types []resourceType) []byte {
	values, typeNames, keys := &stringPool{}, &stringPool{}, &stringPool{}
	var chunks writer
	for i, t := range types {
		typeNames.add(t.name)

		// Every configuration its values use is a table of its own.
		type config struct{ density, sdk uint16 }
		var configs []config
		seen := map[config]bool{}
		for _, r := range t.entries {
			for _, v := range r.values {
				c := config{v.density, v.sdk}
				if !seen[c] {
					seen[c] = true
					configs = append(configs, c)
				}
			}
		}

		var fields, flags writer
		fields.u8(uint8(i+1), 0)
		fields.u16(uint16(len(configs)))
		fields.u32(uint32(len(t.entries)))
		for range t.entries {
			flags.u32(0)
		}
		chunks.chunk(0x0202, fields.Bytes(), flags.Bytes())

		for _, c := range configs {
			var offsets, entries, fields writer
			for _, r := range t.entries {
				var value any
				for _, v := range r.values {
					if v.density == c.density && v.sdk == c.sdk {
						value = v.value
					}
				}
				if value == nil {
					offsets.u32(0xFFFFFFFF)
					continue
				}
				offsets.u32(uint32(entries.Len()))
				key := keys.add(r.name)
				s, complex := value.(style)
				if !complex {
					kind, data, _ := typed(values, value)
					entries.u16(8, 0)
					entries.u32(key)
					entries.u16(8)
					entries.u8(0, kind)
					entries.u32(data)
					continue
				}
				entries.u16(16, 1)
				entries.u32(key, s.parent, uint32(len(s.items)))
				for _, item := range s.items { // already in the order of their ids
					kind, data, _ := typed(values, item.value)
					entries.u32(attrIDs[item.name])
					entries.u16(8)
					entries.u8(0, kind)
					entries.u32(data)
				}
			}
			const configSize = 64
			fields.u8(uint8(i+1), 0, 0, 0)
			fields.u32(uint32(len(t.entries)), uint32(20+configSize+offsets.Len()))
			fields.u32(configSize, 0, 0)
			fields.u8(0, 0) // orientation, touchscreen
			fields.u16(c.density)
			fields.u32(0, 0)
			fields.u16(c.sdk, 0)
			fields.Write(make([]byte, configSize-28))
			chunks.chunk(0x0201, fields.Bytes(), append(offsets.Bytes(), entries.Bytes()...))
		}
	}

	var fields, body, out writer
	name := make([]uint16, 128)
	copy(name[:127], utf16.Encode([]rune(id)))
	typePool, keyPool := typeNames.chunk(), keys.chunk()
	const headerSize = 288
	fields.u32(packageID)
	fields.u16(name...)
	fields.u32(headerSize, uint32(len(types)), uint32(headerSize+len(typePool)), uint32(len(keys.list)), 0)
	body.Write(values.chunk())
	body.chunk(0x0200, fields.Bytes(), append(append(typePool, keyPool...), chunks.Bytes()...))

	out.chunk(0x0002, []byte{1, 0, 0, 0}, body.Bytes())
	return out.Bytes()
}
