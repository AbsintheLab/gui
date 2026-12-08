package scene

/*
#include <stdlib.h>
#include "types/scene.h"
*/
import "C"
import (
	"fmt"
	"math"
	"runtime"
	"slices"
	"unsafe"
)

// Model is a loaded file: a template that Place puts in the world, as many times as needed.
type Model struct {
	c          *C.ModelData
	animations []string
}

// LoadModel reads a .glb or .gltf file (with embedded or base64 buffers).
func LoadModel(path string) (*Model, error) {
	f, err := readGLTF(path)
	if err != nil {
		return nil, fmt.Errorf("vulkan: %s: %w", path, err)
	}
	b := &builder{f: f, skinBase: map[int]int{}, rigid: map[int]int{}, texIndex: map[int]int32{}}
	if err := b.build(); err != nil {
		return nil, fmt.Errorf("vulkan: %s: %w", path, err)
	}
	if len(b.indices) == 0 {
		return nil, fmt.Errorf("vulkan: %s: no triangles to draw", path)
	}
	m := &Model{c: b.toC()}
	for _, a := range b.anims {
		m.animations = append(m.animations, a.name)
	}
	runtime.SetFinalizer(m, (*Model).free)
	return m, nil
}

// Animations lists the animation names found in the file.
func (m *Model) Animations() []string {
	return slices.Clone(m.animations)
}

type channel struct {
	node   int32
	path   uint32
	interp uint32
	times  []float32
	values []float32
}

type animation struct {
	name     string
	duration float32
	channels []channel
}

type builder struct {
	f          *gltfFile
	vertices   []float32
	indices    []uint32
	draws      []C.ModelDraw
	textures   []*imageData
	texIndex   map[int]int32
	nodes      []C.ModelNode
	nodeIndex  map[int]int32 // glTF node -> position in nodes
	joints     []mat4        // rest pose joint matrices
	jointNodes []int32
	inverse    []mat4
	skinBase   map[int]int
	rigid      map[int]int // glTF node -> joint that moves its rigid mesh
	anims      []animation
}

type imageData struct {
	width, height int
	rgba          []byte
}

func (b *builder) addJoint(rest mat4, node int32, inverse mat4) int {
	b.joints = append(b.joints, rest)
	b.jointNodes = append(b.jointNodes, node)
	b.inverse = append(b.inverse, inverse)
	return len(b.joints) - 1
}

func (b *builder) build() error {
	order, world, parent, err := b.f.worlds()
	if err != nil {
		return err
	}
	b.addJoint(identity, -1, identity)

	b.nodeIndex = make(map[int]int32, len(order))
	for _, ni := range order {
		b.nodeIndex[ni] = int32(len(b.nodes))
		n := &b.f.doc.Nodes[ni]
		cn := C.ModelNode{parent: -1, rotation: [4]C.float{0, 0, 0, 1}, scale: [3]C.float{1, 1, 1}}
		if parent[ni] >= 0 {
			cn.parent = C.int32_t(b.nodeIndex[parent[ni]])
		}
		if len(n.Matrix) == 16 {
			cn.has_matrix = true
			for k := range 16 {
				cn.matrix[k] = C.float(n.Matrix[k])
			}
		}
		for k := range min(len(n.Translation), 3) {
			cn.translation[k] = C.float(n.Translation[k])
		}
		for k := range min(len(n.Rotation), 4) {
			cn.rotation[k] = C.float(n.Rotation[k])
		}
		for k := range min(len(n.Scale), 3) {
			cn.scale[k] = C.float(n.Scale[k])
		}
		b.nodes = append(b.nodes, cn)
	}

	for _, ni := range order {
		n := &b.f.doc.Nodes[ni]
		if n.Mesh == nil {
			continue
		}
		if *n.Mesh < 0 || *n.Mesh >= len(b.f.doc.Meshes) {
			return fmt.Errorf("%w: mesh %d out of range", errFormat, *n.Mesh)
		}
		skinBase := -1
		if n.Skin != nil {
			if skinBase, err = b.skin(*n.Skin, world); err != nil {
				return err
			}
		}
		rigid, ok := b.rigid[ni]
		if !ok {
			// Meshes without a skin follow their node, so node animation moves them too.
			rigid = b.addJoint(world[ni], b.nodeIndex[ni], identity)
			b.rigid[ni] = rigid
		}
		for _, p := range b.f.doc.Meshes[*n.Mesh].Primitives {
			if p.Mode != nil && *p.Mode != 4 {
				continue // only triangle lists
			}
			if err := b.primitive(p, rigid, skinBase); err != nil {
				return err
			}
		}
	}
	return b.animations()
}

// skin adds the joints of a skin and returns the index of its first joint.
func (b *builder) skin(i int, world []mat4) (int, error) {
	if base, ok := b.skinBase[i]; ok {
		return base, nil
	}
	if i < 0 || i >= len(b.f.doc.Skins) {
		return 0, fmt.Errorf("%w: skin %d out of range", errFormat, i)
	}
	s := b.f.doc.Skins[i]
	var ibm []float64
	if s.InverseBindMatrices != nil {
		var err error
		if ibm, _, err = b.f.values(*s.InverseBindMatrices); err != nil {
			return 0, err
		}
		if len(ibm) < len(s.Joints)*16 {
			return 0, fmt.Errorf("%w: skin %d has too few inverse bind matrices", errFormat, i)
		}
	}
	base := len(b.joints)
	for j, node := range s.Joints {
		if node < 0 || node >= len(world) {
			return 0, fmt.Errorf("%w: joint %d out of range", errFormat, node)
		}
		inv := identity
		if ibm != nil {
			for k := range 16 {
				inv[k] = float32(ibm[j*16+k])
			}
		}
		idx, ok := b.nodeIndex[node]
		if !ok {
			idx = -1
		}
		b.addJoint(world[node].mul(inv), idx, inv)
	}
	b.skinBase[i] = base
	return base, nil
}

func (b *builder) primitive(p gltfPrimitive, rigid, skinBase int) error {
	posIdx, ok := p.Attributes["POSITION"]
	if !ok {
		return nil
	}
	pos, pc, err := b.f.values(posIdx)
	if err != nil || pc != 3 {
		return fmt.Errorf("%w: bad POSITION", errFormat)
	}
	count := len(pos) / 3

	optional := func(name string, want int) ([]float64, error) {
		i, ok := p.Attributes[name]
		if !ok {
			return nil, nil
		}
		v, c, err := b.f.values(i)
		if err != nil {
			return nil, err
		}
		if c != want || len(v) != count*want {
			return nil, fmt.Errorf("%w: bad %s", errFormat, name)
		}
		return v, nil
	}

	color := [4]float32{1, 1, 1, 1}
	texture := int32(-1)
	texCoord := 0
	if p.Material != nil {
		if *p.Material < 0 || *p.Material >= len(b.f.doc.Materials) {
			return fmt.Errorf("%w: material %d out of range", errFormat, *p.Material)
		}
		if pbr := b.f.doc.Materials[*p.Material].PbrMetallicRoughness; pbr != nil {
			copy(color[:], pbr.BaseColorFactor)
			if pbr.BaseColorTexture != nil {
				texCoord = pbr.BaseColorTexture.TexCoord
				if texture, err = b.texture(pbr.BaseColorTexture.Index); err != nil {
					return err
				}
			}
		}
	}

	normals, err := optional("NORMAL", 3)
	if err != nil {
		return err
	}
	uvs, err := optional(fmt.Sprintf("TEXCOORD_%d", texCoord), 2)
	if err != nil {
		return err
	}
	var joints, weights []float64
	if skinBase >= 0 {
		if joints, err = optional("JOINTS_0", 4); err != nil {
			return err
		}
		if weights, err = optional("WEIGHTS_0", 4); err != nil {
			return err
		}
	}
	skinned := joints != nil && weights != nil

	first := uint32(len(b.vertices) / 16)
	for v := range count {
		var n [3]float32
		if normals != nil {
			n = [3]float32{float32(normals[v*3]), float32(normals[v*3+1]), float32(normals[v*3+2])}
		}
		var uv [2]float32
		if uvs != nil {
			uv = [2]float32{float32(uvs[v*2]), float32(uvs[v*2+1])}
		}
		j := [4]float32{float32(rigid), 0, 0, 0}
		w := [4]float32{1, 0, 0, 0}
		if skinned {
			for k := range 4 {
				j[k] = float32(skinBase + int(joints[v*4+k]))
				w[k] = float32(weights[v*4+k])
			}
		}
		b.vertices = append(b.vertices, float32(pos[v*3]), float32(pos[v*3+1]), float32(pos[v*3+2]),
			n[0], n[1], n[2], uv[0], uv[1], j[0], j[1], j[2], j[3], w[0], w[1], w[2], w[3])
	}

	start := len(b.indices)
	if p.Indices != nil {
		idx, _, err := b.f.values(*p.Indices)
		if err != nil {
			return err
		}
		for _, i := range idx {
			if i < 0 || int(i) >= count {
				return fmt.Errorf("%w: index %v out of range", errFormat, i)
			}
			b.indices = append(b.indices, first+uint32(i))
		}
	} else {
		for i := range count {
			b.indices = append(b.indices, first+uint32(i))
		}
	}
	b.indices = b.indices[:start+(len(b.indices)-start)/3*3]
	if normals == nil {
		b.smoothNormals(first, b.indices[start:])
	}
	for k := range 4 {
		color[k] = max(color[k], 0)
	}
	b.draws = append(b.draws, C.ModelDraw{
		first_index: C.uint32_t(start),
		index_count: C.uint32_t(len(b.indices) - start),
		color:       [4]C.float{C.float(color[0]), C.float(color[1]), C.float(color[2]), C.float(color[3])},
		texture:     C.int32_t(texture),
	})
	return nil
}

var pathComps = map[string]struct {
	path  uint32
	comps int
}{
	"translation": {C.MODEL_PATH_TRANSLATION, 3},
	"rotation":    {C.MODEL_PATH_ROTATION, 4},
	"scale":       {C.MODEL_PATH_SCALE, 3},
}

var interpolations = map[string]uint32{
	"":            C.MODEL_INTERP_LINEAR,
	"LINEAR":      C.MODEL_INTERP_LINEAR,
	"STEP":        C.MODEL_INTERP_STEP,
	"CUBICSPLINE": C.MODEL_INTERP_CUBICSPLINE,
}

func toFloat32(v []float64) []float32 {
	out := make([]float32, len(v))
	for i, x := range v {
		out[i] = float32(x)
	}
	return out
}

func (b *builder) animations() error {
	for ai, a := range b.f.doc.Animations {
		anim := animation{name: a.Name}
		for _, ch := range a.Channels {
			target, ok := pathComps[ch.Target.Path]
			if !ok || ch.Target.Node == nil {
				continue // morph target weights are not supported
			}
			node, ok := b.nodeIndex[*ch.Target.Node]
			if !ok {
				continue
			}
			if ch.Sampler < 0 || ch.Sampler >= len(a.Samplers) {
				return fmt.Errorf("%w: animation %d sampler %d out of range", errFormat, ai, ch.Sampler)
			}
			s := a.Samplers[ch.Sampler]
			interp, ok := interpolations[s.Interpolation]
			if !ok {
				return fmt.Errorf("%w: interpolation %q", errFormat, s.Interpolation)
			}
			times, tc, err := b.f.values(s.Input)
			if err != nil {
				return err
			}
			values, vc, err := b.f.values(s.Output)
			if err != nil {
				return err
			}
			keys := 1
			if interp == C.MODEL_INTERP_CUBICSPLINE {
				keys = 3
			}
			if tc != 1 || vc != target.comps || len(values) != len(times)*target.comps*keys {
				return fmt.Errorf("%w: animation %d has mismatched keyframes", errFormat, ai)
			}
			if len(times) == 0 {
				continue
			}
			anim.duration = max(anim.duration, float32(times[len(times)-1]))
			anim.channels = append(anim.channels, channel{
				node: node, path: target.path, interp: interp, times: toFloat32(times), values: toFloat32(values),
			})
		}
		b.anims = append(b.anims, anim)
	}
	return nil
}

// smoothNormals fills missing normals by averaging the faces around each vertex.
func (b *builder) smoothNormals(first uint32, tris []uint32) {
	v := b.vertices
	at := func(i uint32) [3]float32 { return [3]float32{v[i*16], v[i*16+1], v[i*16+2]} }
	for t := 0; t+2 < len(tris); t += 3 {
		a, bb, c := at(tris[t]), at(tris[t+1]), at(tris[t+2])
		e1 := [3]float32{bb[0] - a[0], bb[1] - a[1], bb[2] - a[2]}
		e2 := [3]float32{c[0] - a[0], c[1] - a[1], c[2] - a[2]}
		n := [3]float32{e1[1]*e2[2] - e1[2]*e2[1], e1[2]*e2[0] - e1[0]*e2[2], e1[0]*e2[1] - e1[1]*e2[0]}
		for _, i := range tris[t : t+3] {
			v[i*16+3] += n[0]
			v[i*16+4] += n[1]
			v[i*16+5] += n[2]
		}
	}
	for i := first; i < uint32(len(v)/16); i++ {
		n := normalize([3]float32{v[i*16+3], v[i*16+4], v[i*16+5]})
		v[i*16+3], v[i*16+4], v[i*16+5] = n[0], n[1], n[2]
	}
}

func (b *builder) texture(i int) (int32, error) {
	if i < 0 || i >= len(b.f.doc.Textures) || b.f.doc.Textures[i].Source == nil {
		return -1, nil
	}
	src := *b.f.doc.Textures[i].Source
	if idx, ok := b.texIndex[src]; ok {
		return idx, nil
	}
	img, err := b.f.image(src)
	if err != nil {
		return -1, err
	}
	idx := int32(len(b.textures))
	b.textures = append(b.textures, &imageData{img.Rect.Dx(), img.Rect.Dy(), img.Pix})
	b.texIndex[src] = idx
	return idx, nil
}

// bounds measures the model in its rest pose, skinning each vertex on the CPU.
func (b *builder) bounds() (lo, hi [3]float32) {
	lo = [3]float32{math.MaxFloat32, math.MaxFloat32, math.MaxFloat32}
	hi = [3]float32{-math.MaxFloat32, -math.MaxFloat32, -math.MaxFloat32}
	v := b.vertices
	for i := 0; i+16 <= len(v); i += 16 {
		p := [3]float32{v[i], v[i+1], v[i+2]}
		var s [3]float32
		for k := range 4 {
			w := v[i+12+k]
			if w == 0 {
				continue
			}
			j := int(v[i+8+k])
			if j < 0 || j >= len(b.joints) {
				j = 0
			}
			q := b.joints[j].point(p)
			s[0] += w * q[0]
			s[1] += w * q[1]
			s[2] += w * q[2]
		}
		for k := range 3 {
			lo[k] = min(lo[k], s[k])
			hi[k] = max(hi[k], s[k])
		}
	}
	return lo, hi
}

func cbytes[T any](s []T) unsafe.Pointer {
	if len(s) == 0 {
		return nil
	}
	var zero T
	return C.CBytes(unsafe.Slice((*byte)(unsafe.Pointer(&s[0])), len(s)*int(unsafe.Sizeof(zero))))
}

func carray[T any](n int) []T {
	var zero T
	return unsafe.Slice((*T)(C.calloc(C.size_t(n), C.size_t(unsafe.Sizeof(zero)))), n)
}

func (b *builder) toC() *C.ModelData {
	d := &carray[C.ModelData](1)[0]
	d.vertices = (*C.float)(cbytes(b.vertices))
	d.vertex_count = C.uint32_t(len(b.vertices) / 16)
	d.indices = (*C.uint32_t)(cbytes(b.indices))
	d.index_count = C.uint32_t(len(b.indices))
	d.draws = (*C.ModelDraw)(cbytes(b.draws))
	d.draw_count = C.uint32_t(len(b.draws))
	d.joints = (*C.float)(cbytes(b.joints))
	d.joint_count = C.uint32_t(len(b.joints))
	d.joint_nodes = (*C.int32_t)(cbytes(b.jointNodes))
	d.inverse_bind = (*C.float)(cbytes(b.inverse))
	d.nodes = (*C.ModelNode)(cbytes(b.nodes))
	d.node_count = C.uint32_t(len(b.nodes))
	if len(b.textures) > 0 {
		texs := carray[C.ModelTexture](len(b.textures))
		for i, t := range b.textures {
			texs[i].width = C.uint32_t(t.width)
			texs[i].height = C.uint32_t(t.height)
			texs[i].rgba = (*C.uint8_t)(cbytes(t.rgba))
		}
		d.textures = &texs[0]
		d.texture_count = C.uint32_t(len(b.textures))
	}
	if len(b.anims) > 0 {
		anims := carray[C.ModelAnimation](len(b.anims))
		for i, a := range b.anims {
			anims[i].duration = C.float(a.duration)
			if len(a.channels) == 0 {
				continue
			}
			chans := carray[C.ModelChannel](len(a.channels))
			for k, ch := range a.channels {
				chans[k] = C.ModelChannel{
					node:          C.int32_t(ch.node),
					path:          C.uint32_t(ch.path),
					interpolation: C.uint32_t(ch.interp),
					key_count:     C.uint32_t(len(ch.times)),
					times:         (*C.float)(cbytes(ch.times)),
					values:        (*C.float)(cbytes(ch.values)),
				}
			}
			anims[i].channels = &chans[0]
			anims[i].channel_count = C.uint32_t(len(a.channels))
		}
		d.animations = &anims[0]
		d.animation_count = C.uint32_t(len(b.anims))
	}
	lo, hi := b.bounds()
	for k := range 3 {
		d.bounds_min[k] = C.float(lo[k])
		d.bounds_max[k] = C.float(hi[k])
	}
	return d
}

func (m *Model) free() {
	d := m.c
	if d == nil {
		return
	}
	m.c = nil
	if d.textures != nil {
		for _, t := range unsafe.Slice(d.textures, d.texture_count) {
			C.free(unsafe.Pointer(t.rgba))
		}
		C.free(unsafe.Pointer(d.textures))
	}
	if d.animations != nil {
		for _, a := range unsafe.Slice(d.animations, d.animation_count) {
			if a.channels == nil {
				continue
			}
			for _, ch := range unsafe.Slice(a.channels, a.channel_count) {
				C.free(unsafe.Pointer(ch.times))
				C.free(unsafe.Pointer(ch.values))
			}
			C.free(unsafe.Pointer(a.channels))
		}
		C.free(unsafe.Pointer(d.animations))
	}
	C.free(unsafe.Pointer(d.vertices))
	C.free(unsafe.Pointer(d.indices))
	C.free(unsafe.Pointer(d.draws))
	C.free(unsafe.Pointer(d.joints))
	C.free(unsafe.Pointer(d.joint_nodes))
	C.free(unsafe.Pointer(d.inverse_bind))
	C.free(unsafe.Pointer(d.nodes))
	C.free(unsafe.Pointer(d))
}
