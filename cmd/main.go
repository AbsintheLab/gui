package main

import (
	"fmt"

	"github.com/ViitoJooj/gui"
)

var buttonStyle = gui.Styles{
	MarginTop:             60,
	MarginLeft:            40,
	PaddingTop:            10,
	PaddingDown:           10,
	PaddingLeft:           20,
	PaddingRight:          20,
	BackgroundColor:       "#2563eb",
	Color:                 "#fff",
	BorderRadiusUpLeft:    8,
	BorderRadiusUpRight:   8,
	BorderRadiusDownLeft:  8,
	BorderRadiusDownRight: 8,
}

var appStyle = gui.Styles{
	BackgroundColor: "#091c44",
}

func main() {
	app := gui.New().SetSize(600, 400).SetStyle(&appStyle)

	for i := 0; i < 5; i++ {
		app.Button(nil).SetText("Sem style").OnClick(func() {
			fmt.Println("Botão invisivel")
		})

		app.Button(&buttonStyle).SetText("Clique aqui").OnClick(func() {
			fmt.Println("clicou!")
		})
	}

	app.Start()
}
