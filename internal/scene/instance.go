package scene

/*
#include "types/scene.h"
*/
import "C"
import (
	"fmt"
	"slices"
	"sync"
	"sync/atomic"
)

// OnInstance tells the running engine that an instance moved, changed animation or was
// removed. The gui package sets it.
var OnInstance func(id uint64, op int32, position [3]float32, animation int32)

var instanceIDs atomic.Uint64

// Instance is one placed copy of a Model. Copies share the model's data but each has its own
// position and animation. Its methods work before Start and while the window is open,
// from any goroutine; views follow on their next frame.
type Instance struct {
	id        uint64
	model     *Model
	mu        sync.Mutex
	position  [3]float32
	animation int32
	removed   bool
}

// Place puts a copy of the model at x, y, z. Pass the result to Apply to show it.
func (m *Model) Place(x, y, z float32) *Instance {
	return &Instance{id: instanceIDs.Add(1), model: m, position: [3]float32{x, y, z}, animation: -1}
}

// Place moves the instance to x, y, z.
func (i *Instance) Place(x, y, z float32) *Instance {
	i.mu.Lock()
	pos := [3]float32{x, y, z}
	if i.position == pos {
		i.mu.Unlock()
		return i
	}
	i.position = pos
	i.sendLocked(C.INSTANCE_PLACE)
	return i
}

// PlayAnimation plays the named animation of the model in a loop, from the start.
// Unknown names panic; Model.Animations lists the valid ones.
func (i *Instance) PlayAnimation(name string) *Instance {
	idx := slices.Index(i.model.animations, name)
	if idx < 0 {
		panic(fmt.Sprintf("vulkan: PlayAnimation: animação %q não existe (disponíveis: %q)", name, i.model.animations))
	}
	i.mu.Lock()
	i.animation = int32(idx)
	i.sendLocked(C.INSTANCE_PLAY)
	return i
}

// Remove takes the instance out of every view. Apply brings it back where it was.
func (i *Instance) Remove() {
	i.mu.Lock()
	i.removed = true
	i.sendLocked(C.INSTANCE_REMOVE)
}

func (i *Instance) sendLocked(op int32) {
	defer i.mu.Unlock()
	if OnInstance == nil || (i.removed && op != C.INSTANCE_REMOVE) {
		return
	}
	OnInstance(i.id, op, i.position, i.animation)
}

func (*Instance) sceneObject() {}

// Restore clears Remove on the instances among objects, since applying them again shows them.
func Restore(objects []Object) {
	for _, o := range objects {
		if i, ok := o.(*Instance); ok {
			i.mu.Lock()
			i.removed = false
			i.mu.Unlock()
		}
	}
}

// Live drops the removed instances from objects in place.
func Live(objects []Object) []Object {
	out := objects[:0]
	for _, o := range objects {
		if i, ok := o.(*Instance); ok {
			i.mu.Lock()
			gone := i.removed
			i.mu.Unlock()
			if gone {
				continue
			}
		}
		out = append(out, o)
	}
	clear(objects[len(out):])
	return out
}

func Compact(objects []Object) []Object {
	out := objects[:0:0]
	for _, o := range objects {
		switch v := o.(type) {
		case nil:
			continue
		case *Instance:
			if v == nil {
				continue
			}
		case *Camera:
			if v == nil {
				continue
			}
		case *Light:
			if v == nil {
				continue
			}
		}
		out = append(out, o)
	}
	return out
}
