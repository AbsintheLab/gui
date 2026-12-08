package scene

import (
	"bytes"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"image"
	"image/draw"
	_ "image/jpeg"
	_ "image/png"
	"math"
	"os"
	"path/filepath"
	"strings"
)

type gltfDoc struct {
	Scene  *int
	Scenes []struct {
		Nodes []int
	}
	Nodes  []gltfNode
	Meshes []struct {
		Primitives []gltfPrimitive
	}
	Accessors   []gltfAccessor
	BufferViews []gltfBufferView
	Buffers     []struct {
		URI string
	}
	Skins []struct {
		Joints              []int
		InverseBindMatrices *int
	}
	Materials []struct {
		PbrMetallicRoughness *struct {
			BaseColorFactor  []float32
			BaseColorTexture *struct {
				Index    int
				TexCoord int
			}
		}
	}
	Textures []struct {
		Source *int
	}
	Images []struct {
		URI        string
		BufferView *int
	}
	Animations []gltfAnimation
}

type gltfAnimation struct {
	Name     string
	Channels []struct {
		Sampler int
		Target  struct {
			Node *int
			Path string
		}
	}
	Samplers []struct {
		Input         int
		Output        int
		Interpolation string
	}
}

type gltfNode struct {
	Children    []int
	Mesh        *int
	Skin        *int
	Matrix      []float32
	Translation []float32
	Rotation    []float32
	Scale       []float32
}

type gltfPrimitive struct {
	Attributes map[string]int
	Indices    *int
	Material   *int
	Mode       *int
}

type gltfAccessor struct {
	BufferView    *int
	ByteOffset    int
	ComponentType int
	Normalized    bool
	Count         int
	Type          string
}

type gltfBufferView struct {
	Buffer     int
	ByteOffset int
	ByteLength int
	ByteStride int
}

const (
	glbMagic     = 0x46546C67 // "glTF"
	glbChunkJSON = 0x4E4F534A
	glbChunkBIN  = 0x004E4942
)

var errFormat = errors.New("invalid glTF")

type mat4 [16]float32 // column-major, like glTF

var identity = mat4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}

func (a mat4) mul(b mat4) mat4 {
	var r mat4
	for c := range 4 {
		for row := range 4 {
			var v float32
			for k := range 4 {
				v += a[k*4+row] * b[c*4+k]
			}
			r[c*4+row] = v
		}
	}
	return r
}

func (a mat4) point(p [3]float32) [3]float32 {
	return [3]float32{
		a[0]*p[0] + a[4]*p[1] + a[8]*p[2] + a[12],
		a[1]*p[0] + a[5]*p[1] + a[9]*p[2] + a[13],
		a[2]*p[0] + a[6]*p[1] + a[10]*p[2] + a[14],
	}
}

func (a mat4) dir(p [3]float32) [3]float32 {
	return [3]float32{
		a[0]*p[0] + a[4]*p[1] + a[8]*p[2],
		a[1]*p[0] + a[5]*p[1] + a[9]*p[2],
		a[2]*p[0] + a[6]*p[1] + a[10]*p[2],
	}
}

func normalize(v [3]float32) [3]float32 {
	l := float32(math.Sqrt(float64(v[0]*v[0] + v[1]*v[1] + v[2]*v[2])))
	if l == 0 {
		return [3]float32{0, 0, 1}
	}
	return [3]float32{v[0] / l, v[1] / l, v[2] / l}
}

func (n *gltfNode) local() mat4 {
	if len(n.Matrix) == 16 {
		return mat4(n.Matrix)
	}
	t := [3]float32{0, 0, 0}
	q := [4]float32{0, 0, 0, 1}
	s := [3]float32{1, 1, 1}
	copy(t[:], n.Translation)
	copy(q[:], n.Rotation)
	copy(s[:], n.Scale)
	x, y, z, w := q[0], q[1], q[2], q[3]
	return mat4{
		(1 - 2*(y*y+z*z)) * s[0], (2 * (x*y + z*w)) * s[0], (2 * (x*z - y*w)) * s[0], 0,
		(2 * (x*y - z*w)) * s[1], (1 - 2*(x*x+z*z)) * s[1], (2 * (y*z + x*w)) * s[1], 0,
		(2 * (x*z + y*w)) * s[2], (2 * (y*z - x*w)) * s[2], (1 - 2*(x*x+y*y)) * s[2], 0,
		t[0], t[1], t[2], 1,
	}
}

type gltfFile struct {
	doc     gltfDoc
	buffers [][]byte
}

func readGLTF(path string) (*gltfFile, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		return nil, err
	}
	f := &gltfFile{}
	var bin []byte
	jsonData := data
	if len(data) >= 12 && binary.LittleEndian.Uint32(data) == glbMagic {
		jsonData = nil
		for off := 12; off+8 <= len(data); {
			size := int(binary.LittleEndian.Uint32(data[off:]))
			kind := binary.LittleEndian.Uint32(data[off+4:])
			if size < 0 || off+8+size > len(data) {
				return nil, fmt.Errorf("%w: truncated GLB chunk", errFormat)
			}
			chunk := data[off+8 : off+8+size]
			switch kind {
			case glbChunkJSON:
				jsonData = chunk
			case glbChunkBIN:
				bin = chunk
			}
			off += 8 + size
		}
		if jsonData == nil {
			return nil, fmt.Errorf("%w: GLB without JSON chunk", errFormat)
		}
	}
	if err := json.Unmarshal(jsonData, &f.doc); err != nil {
		return nil, fmt.Errorf("%w: %v", errFormat, err)
	}

	dir := filepath.Dir(path)
	for i, b := range f.doc.Buffers {
		if b.URI == "" {
			if i != 0 || bin == nil {
				return nil, fmt.Errorf("%w: buffer %d has no data", errFormat, i)
			}
			f.buffers = append(f.buffers, bin)
			continue
		}
		raw, err := loadURI(dir, b.URI)
		if err != nil {
			return nil, err
		}
		f.buffers = append(f.buffers, raw)
	}
	return f, nil
}

func loadURI(dir, uri string) ([]byte, error) {
	if rest, ok := strings.CutPrefix(uri, "data:"); ok {
		_, payload, found := strings.Cut(rest, ";base64,")
		if !found {
			return nil, fmt.Errorf("%w: only base64 data URIs are supported", errFormat)
		}
		return base64.StdEncoding.DecodeString(payload)
	}
	return os.ReadFile(filepath.Join(dir, filepath.FromSlash(uri)))
}

func (f *gltfFile) bufferView(i int) ([]byte, int, error) {
	if i < 0 || i >= len(f.doc.BufferViews) {
		return nil, 0, fmt.Errorf("%w: bufferView %d out of range", errFormat, i)
	}
	v := f.doc.BufferViews[i]
	if v.Buffer < 0 || v.Buffer >= len(f.buffers) {
		return nil, 0, fmt.Errorf("%w: buffer %d out of range", errFormat, v.Buffer)
	}
	buf := f.buffers[v.Buffer]
	if v.ByteOffset < 0 || v.ByteLength < 0 || v.ByteOffset+v.ByteLength > len(buf) {
		return nil, 0, fmt.Errorf("%w: bufferView %d out of bounds", errFormat, i)
	}
	return buf[v.ByteOffset : v.ByteOffset+v.ByteLength], v.ByteStride, nil
}

var typeComps = map[string]int{"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
var componentSize = map[int]int{5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4}

// values reads an accessor as float64s, applying glTF normalization; comps is values per element.
func (f *gltfFile) values(i int) (vals []float64, comps int, err error) {
	if i < 0 || i >= len(f.doc.Accessors) {
		return nil, 0, fmt.Errorf("%w: accessor %d out of range", errFormat, i)
	}
	a := f.doc.Accessors[i]
	comps, ok1 := typeComps[a.Type]
	size, ok2 := componentSize[a.ComponentType]
	if !ok1 || !ok2 || a.Count < 0 {
		return nil, 0, fmt.Errorf("%w: accessor %d has unsupported type %s/%d", errFormat, i, a.Type, a.ComponentType)
	}
	vals = make([]float64, a.Count*comps)
	if a.BufferView == nil {
		return vals, comps, nil
	}
	data, stride, err := f.bufferView(*a.BufferView)
	if err != nil {
		return nil, 0, err
	}
	if stride == 0 {
		stride = comps * size
	}
	for e := range a.Count {
		for c := range comps {
			off := a.ByteOffset + e*stride + c*size
			if off < 0 || off+size > len(data) {
				return nil, 0, fmt.Errorf("%w: accessor %d out of bounds", errFormat, i)
			}
			vals[e*comps+c] = component(data[off:], a.ComponentType, a.Normalized)
		}
	}
	return vals, comps, nil
}

func component(b []byte, kind int, normalized bool) float64 {
	switch kind {
	case 5126:
		return float64(math.Float32frombits(binary.LittleEndian.Uint32(b)))
	case 5125:
		return float64(binary.LittleEndian.Uint32(b))
	case 5121:
		if normalized {
			return float64(b[0]) / 255
		}
		return float64(b[0])
	case 5123:
		v := binary.LittleEndian.Uint16(b)
		if normalized {
			return float64(v) / 65535
		}
		return float64(v)
	case 5120:
		if normalized {
			return math.Max(float64(int8(b[0]))/127, -1)
		}
		return float64(int8(b[0]))
	case 5122:
		v := int16(binary.LittleEndian.Uint16(b))
		if normalized {
			return math.Max(float64(v)/32767, -1)
		}
		return float64(v)
	}
	return 0
}

func (f *gltfFile) image(i int) (*image.NRGBA, error) {
	if i < 0 || i >= len(f.doc.Images) {
		return nil, fmt.Errorf("%w: image %d out of range", errFormat, i)
	}
	src := f.doc.Images[i]
	var data []byte
	var err error
	if src.BufferView != nil {
		data, _, err = f.bufferView(*src.BufferView)
	} else {
		return nil, fmt.Errorf("%w: external image files are not supported yet", errFormat)
	}
	if err != nil {
		return nil, err
	}
	img, _, err := image.Decode(bytes.NewReader(data))
	if err != nil {
		return nil, fmt.Errorf("image %d: %w", i, err)
	}
	out := image.NewNRGBA(img.Bounds())
	draw.Draw(out, out.Bounds(), img, img.Bounds().Min, draw.Src)
	return out, nil
}

// worlds returns the world matrix and parent (-1 for roots) of every node reachable
// from the default scene, plus the nodes in visit order (parents before children).
func (f *gltfFile) worlds() (order []int, world []mat4, parent []int, err error) {
	world = make([]mat4, len(f.doc.Nodes))
	parent = make([]int, len(f.doc.Nodes))
	seen := make([]bool, len(f.doc.Nodes))
	var roots []int
	if len(f.doc.Scenes) > 0 {
		s := 0
		if f.doc.Scene != nil {
			s = *f.doc.Scene
		}
		if s < 0 || s >= len(f.doc.Scenes) {
			return nil, nil, nil, fmt.Errorf("%w: scene %d out of range", errFormat, s)
		}
		roots = f.doc.Scenes[s].Nodes
	} else {
		child := make([]bool, len(f.doc.Nodes))
		for _, n := range f.doc.Nodes {
			for _, c := range n.Children {
				if c >= 0 && c < len(child) {
					child[c] = true
				}
			}
		}
		for i := range f.doc.Nodes {
			if !child[i] {
				roots = append(roots, i)
			}
		}
	}

	var visit func(i, up int, base mat4) error
	visit = func(i, up int, base mat4) error {
		if i < 0 || i >= len(f.doc.Nodes) || seen[i] {
			return fmt.Errorf("%w: bad node hierarchy at %d", errFormat, i)
		}
		seen[i] = true
		n := &f.doc.Nodes[i]
		world[i] = base.mul(n.local())
		parent[i] = up
		order = append(order, i)
		for _, c := range n.Children {
			if err := visit(c, i, world[i]); err != nil {
				return err
			}
		}
		return nil
	}
	for _, r := range roots {
		if err := visit(r, -1, identity); err != nil {
			return nil, nil, nil, err
		}
	}
	return order, world, parent, nil
}
