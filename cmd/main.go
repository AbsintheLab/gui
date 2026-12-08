package main

import (
	"log"
	"math"

	"github.com/AbsintheLab/gui"
	"github.com/AbsintheLab/gui/vulkan"
)

const (
	moveSpeed   = 8.0   // unidades por segundo
	turnSpeed   = 1.5   // radianos por segundo, nas setas
	sensitivity = 0.003 // radianos por pixel de mouse
	startHeight = 4.0
)

func main() {
	app := gui.New().SetSize(400, 400).SetFPS(60)
	cam := vulkan.NewCam()
	light := vulkan.NewLight().Intensity(100).Position(100, 100, 100)
	model, err := vulkan.LoadModel("./3d-models/character.glb")
	if err != nil {
		log.Fatal(err)
	}

	app.Vulkan(nil).SetSize(400, 400).
		Apply(cam, light, model.Place(0, 0, 0)).
		OnFrame(fly(app, app.Mouse(), cam))

	app.Start()
}

// fly move a câmera livremente: clique trava o mouse para olhar em volta (Escape solta),
// W/S frente e trás, A/D para os lados, Espaço sobe, C desce, setas giram,
// Shift dobra a velocidade e R volta ao início.
func fly(app *gui.App, mouse gui.Mouse, cam *vulkan.Cam) func(dt float64) {
	x, y, z, yaw, pitch := 0.0, startHeight, 15.0, 0.0, 0.0

	return func(dt float64) {
		if app.Key("mouseleft").Click() && !mouse.Locked() {
			mouse.Lock()
		}
		if app.Key("r").Click() {
			x, y, z, yaw, pitch = 0, startHeight, 15, 0, 0
		}

		// Olhar: mouse travado e setas.
		dx, dy := mouse.Move()
		if !mouse.Locked() {
			dx, dy = 0, 0
		}
		turn := 0.0
		if app.Key("right").Pressed() {
			turn++
		}
		if app.Key("left").Pressed() {
			turn--
		}
		yaw += turn*turnSpeed*dt + dx*sensitivity
		pitch = max(-1.4, min(1.4, pitch-dy*sensitivity)) // não deixa virar de cabeça para baixo

		// Mover: WASD no plano (mesmo olhando para cima), Espaço e C na vertical, sem limite.
		forward, side, vertical := 0.0, 0.0, 0.0
		if app.Key("w").Pressed() {
			forward++
		}
		if app.Key("s").Pressed() {
			forward--
		}
		if app.Key("d").Pressed() {
			side++
		}
		if app.Key("a").Pressed() {
			side--
		}
		if app.Key("space").Pressed() {
			vertical++
		}
		if app.Key("c").Pressed() {
			vertical--
		}
		speed := moveSpeed
		if app.Key("shift").Pressed() {
			speed *= 2
		}
		fx, fz := math.Sin(yaw), -math.Cos(yaw)
		x += (fx*forward - fz*side) * speed * dt
		z += (fz*forward + fx*side) * speed * dt
		y += vertical * speed * dt

		lx := math.Sin(yaw) * math.Cos(pitch)
		ly := math.Sin(pitch)
		lz := -math.Cos(yaw) * math.Cos(pitch)
		cam.Position(float32(x), float32(y), float32(z)).
			LookAt(float32(x+lx), float32(y+ly), float32(z+lz))
	}
}
