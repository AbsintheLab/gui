// Package vulkan provides the 3D objects shown by App.Vulkan: camera, lights and models.
package vulkan

import "github.com/AbsintheLab/gui/internal/scene"

// Object is anything Vulkans.Apply accepts: *Cam, *Light or *Instance (from Model.Place).
type Object = scene.Object

type Cam = scene.Camera

type Light = scene.Light

// Model is a loaded file. Place puts copies of it in the world.
type Model = scene.Model

// Instance is one placed copy of a Model, with its own position and animation.
type Instance = scene.Instance

// NewCam creates a camera. Without Position it frames the models automatically;
// without LookAt it looks at their center.
func NewCam() *Cam {
	return scene.NewCamera()
}

// NewLight creates a light at (100, 100, 100) with intensity 100 (percent).
func NewLight() *Light {
	return scene.NewLight()
}

// LoadModel reads a .glb or .gltf file.
func LoadModel(path string) (*Model, error) {
	return scene.LoadModel(path)
}
