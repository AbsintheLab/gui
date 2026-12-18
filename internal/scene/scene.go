// Package scene holds the 3D objects behind the public gui/vulkan package
// and converts them to the C structs the engine reads.
package scene

/*
#cgo CFLAGS: -I${SRCDIR}/../..
#include <stdlib.h>
#include "types/scene.h"
*/
import "C"
import (
	"runtime"
	"sync"
	"sync/atomic"
	"unsafe"
)

// OnCamera tells the running engine that a camera moved. The gui package sets it.
var OnCamera func(id uint64, camera unsafe.Pointer)

var cameraIDs atomic.Uint64

// Object is anything a Vulkan view accepts in Apply.
type Object interface {
	sceneObject()
}

// Camera methods work before Start and while the window is open: the views using
// the camera follow it on their next frame, from any goroutine.
type Camera struct {
	id          uint64
	mu          sync.Mutex
	position    [3]float32
	target      [3]float32
	hasPosition bool
	hasTarget   bool
	fov         float32
}

func NewCamera() *Camera {
	return &Camera{id: cameraIDs.Add(1)}
}

// Position places the camera. Without it the camera frames all models automatically.
func (c *Camera) Position(x, y, z float32) *Camera {
	c.mu.Lock()
	pos := [3]float32{x, y, z}
	same := c.hasPosition && c.position == pos
	c.position = pos
	c.hasPosition = true
	if !same {
		c.changedLocked()
	}
	c.mu.Unlock()
	return c
}

// LookAt points the camera. Without it the camera looks at the center of the models.
func (c *Camera) LookAt(x, y, z float32) *Camera {
	c.mu.Lock()
	t := [3]float32{x, y, z}
	same := c.hasTarget && c.target == t
	c.target = t
	c.hasTarget = true
	if !same {
		c.changedLocked()
	}
	c.mu.Unlock()
	return c
}

// Fov sets the vertical field of view in degrees (default 45).
func (c *Camera) Fov(degrees float32) *Camera {
	c.mu.Lock()
	same := c.fov == degrees
	c.fov = degrees
	if !same {
		c.changedLocked()
	}
	c.mu.Unlock()
	return c
}

func (c *Camera) fill(sc *C.SceneCamera) {
	c.mu.Lock()
	defer c.mu.Unlock()
	c.fillLocked(sc)
}

func (c *Camera) fillLocked(sc *C.SceneCamera) {
	sc.has_position = C.bool(c.hasPosition)
	sc.has_target = C.bool(c.hasTarget)
	for i := range 3 {
		sc.position[i] = C.float(c.position[i])
		sc.target[i] = C.float(c.target[i])
	}
	sc.fov = C.float(c.fov)
}

func (c *Camera) changedLocked() {
	if OnCamera != nil {
		var sc C.SceneCamera
		c.fillLocked(&sc)
		OnCamera(c.id, unsafe.Pointer(&sc))
	}
}

func (*Camera) sceneObject() {}

type Light struct {
	mu        sync.Mutex
	position  [3]float32
	intensity float32
}

func NewLight() *Light {
	return &Light{position: [3]float32{100, 100, 100}, intensity: 100}
}

func (l *Light) Position(x, y, z float32) *Light {
	l.mu.Lock()
	l.position = [3]float32{x, y, z}
	l.mu.Unlock()
	return l
}

// Intensity is a percentage: 100 is normal brightness, 50 half, 200 double.
func (l *Light) Intensity(percent float32) *Light {
	l.mu.Lock()
	l.intensity = percent
	l.mu.Unlock()
	return l
}

func (*Light) sceneObject() {}

// Mount fills the C Scene at dst, skipping removed instances. The returned func frees what
// Mount allocated; until it runs, the models stay alive so the engine can upload them.
func Mount(dst unsafe.Pointer, objects []Object) (release func()) {
	s := (*C.Scene)(dst)
	var lights []*Light
	var instances []*Instance
	for _, o := range objects {
		switch o := o.(type) {
		case *Camera:
			o.fill(&s.camera)
			s.camera_id = C.uint64_t(o.id)
		case *Light:
			lights = append(lights, o)
		case *Instance:
			o.mu.Lock()
			removed := o.removed
			o.mu.Unlock()
			if o.model != nil && o.model.c != nil && !removed {
				instances = append(instances, o)
			}
		}
	}

	if len(lights) > 0 {
		arr := unsafe.Slice((*C.SceneLight)(C.calloc(C.size_t(len(lights)), C.size_t(unsafe.Sizeof(C.SceneLight{})))), len(lights))
		for i, l := range lights {
			l.mu.Lock()
			for k := range 3 {
				arr[i].position[k] = C.float(l.position[k])
			}
			arr[i].intensity = C.float(l.intensity)
			l.mu.Unlock()
		}
		s.lights, s.lights_len = &arr[0], C.size_t(len(lights))
	}
	if len(instances) > 0 {
		arr := carray[C.SceneInstance](len(instances))
		for k, inst := range instances {
			inst.mu.Lock()
			arr[k] = C.SceneInstance{
				id:        C.uint64_t(inst.id),
				model:     inst.model.c,
				position:  [3]C.float{C.float(inst.position[0]), C.float(inst.position[1]), C.float(inst.position[2])},
				animation: C.int32_t(inst.animation),
			}
			inst.mu.Unlock()
		}
		s.instances, s.instances_len = &arr[0], C.size_t(len(instances))
	}

	return func() {
		C.free(unsafe.Pointer(s.lights))
		C.free(unsafe.Pointer(s.instances))
		s.lights, s.lights_len, s.instances, s.instances_len = nil, 0, nil, 0
		runtime.KeepAlive(instances)
	}
}

// Layout describes the C structs as this package was compiled. The go command does not
// notice edits to headers outside a package's directory, so gui compares this with its
// own view to catch a stale build cache before it corrupts memory.
func Layout() []uintptr {
	var s C.Scene
	var m C.ModelData
	return []uintptr{
		unsafe.Sizeof(s), unsafe.Offsetof(s.lights), unsafe.Offsetof(s.instances_len), unsafe.Sizeof(C.SceneInstance{}),
		unsafe.Sizeof(m), unsafe.Offsetof(m.nodes), unsafe.Offsetof(m.bounds_max),
		unsafe.Sizeof(C.SceneCamera{}), unsafe.Sizeof(C.SceneLight{}), unsafe.Sizeof(C.ModelNode{}),
		unsafe.Sizeof(C.ModelChannel{}), unsafe.Sizeof(C.ModelAnimation{}),
		unsafe.Sizeof(C.ModelDraw{}), unsafe.Sizeof(C.ModelTexture{}),
	}
}
