package evq

import (
	"encoding/binary"
	"math"
)

const (
	KindKey = iota + 1
	KindMouse
	KindClick
)

type Queue struct {
	buf []byte
}

func (q *Queue) Push(kind uint32, id uint64, a, b float32) {
	q.buf = binary.NativeEndian.AppendUint32(q.buf, kind)
	q.buf = binary.NativeEndian.AppendUint64(q.buf, id)
	q.buf = binary.NativeEndian.AppendUint32(q.buf, math.Float32bits(a))
	q.buf = binary.NativeEndian.AppendUint32(q.buf, math.Float32bits(b))
}

const recordSize = 20

func (q *Queue) Drain(fn func(kind uint32, id uint64, a, b uint32)) int {
	n := 0
	b := q.buf
	for len(b) >= recordSize {
		fn(binary.NativeEndian.Uint32(b), binary.NativeEndian.Uint64(b[4:]),
			binary.NativeEndian.Uint32(b[12:]), binary.NativeEndian.Uint32(b[16:]))
		b = b[recordSize:]
		n++
	}
	q.buf = q.buf[:0]
	return n
}
