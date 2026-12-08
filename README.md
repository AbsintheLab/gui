# AbsintheLab/Gui
<p align="center">
    <img src="./img/gopher.png" alt="gopher" width="400">
</p>

## Requisitos

- Go 1.24.4 ou superior.
- Compilador C, porque o pacote usa cgo:
  - Windows: MSYS2 ou MinGW-w64 com `gcc` no PATH (confira com `gcc --version`) e os headers do Vulkan (no MSYS2: `pacman -S mingw-w64-ucrt-x86_64-vulkan-headers`, ou o pacote do seu ambiente, como `mingw-w64-x86_64-vulkan-headers`). Para usar `Vulkan()`, o driver da placa de vídeo precisa ter Vulkan (`vulkan-1.dll`); sem ele, o elemento fica vazio.
  - Linux: `gcc`, `pkg-config`, GTK 3 e os headers do Vulkan (Debian/Ubuntu: `sudo apt install build-essential pkg-config libgtk-3-dev libvulkan-dev`). Funciona em X11 e Wayland. O driver Vulkan só é preciso em tempo de execução para usar `Vulkan()`; sem ele, o elemento fica vazio.
- Plataforma: Windows e Linux abrem janela e mostram `Vulkan()`. macOS, iOS e Android compilam, mas não exibem nada.

## Quick start

### 1. Install the pkg
```bash
go get github.com/AbsintheLab/gui
```
Até o repo ser transferido para a org, o import path é `github.com/AbsintheLab/gui`.

### 2. Code example
```go
package main

import (
    "github.com/AbsintheLab/gui"
)

func main() {
    app := gui.New()
    app.Start()
}
```