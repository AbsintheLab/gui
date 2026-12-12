# AbsintheLab/Gui
<p align="center">
    <img src="./img/gopher.png" alt="gopher" width="400">
</p>

## Requisitos

- Go 1.24.4 ou superior.
- Compilador C, porque o pacote usa cgo:
  - Windows: MSYS2 ou MinGW-w64 com `gcc` no PATH (confira com `gcc --version`). Os headers do Vulkan já vêm no repositório. Para usar `Vulkan()`, o driver da placa de vídeo precisa ter Vulkan (`vulkan-1.dll`); sem ele, o elemento fica vazio.
  - Linux: `gcc`, `pkg-config` e GTK 3 (Debian/Ubuntu: `sudo apt install build-essential pkg-config libgtk-3-dev`). Os headers do Vulkan já vêm no repositório. Funciona em X11 e Wayland. O driver Vulkan só é preciso em tempo de execução para usar `Vulkan()`; sem ele, o elemento fica vazio.
- Para usar `WebView()`, o navegador do sistema precisa existir em tempo de execução (nada a instalar para compilar): no Windows, o WebView2 Runtime (já vem no Windows 11 e no Windows 10 atualizado); no Linux, o WebKitGTK (Debian/Ubuntu: `sudo apt install libwebkit2gtk-4.1-0`). Sem ele, o elemento fica vazio e o motivo aparece no stderr.
- Para usar o pacote `audio`, só é preciso uma saída de som em tempo de execução (nada a instalar para compilar): no Windows, a do próprio sistema; no Linux, PulseAudio/PipeWire ou ALSA. Sem ela, `audio.Load` devolve um erro.
- Plataforma: Windows e Linux abrem janela e mostram `Vulkan()` e `WebView()`. macOS, iOS e Android compilam, mas não exibem nada.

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

### 3. WebView
`WebView()` mostra um site dentro da janela, com o navegador do próprio sistema (WebView2 no Windows, WebKitGTK no Linux). A página fica numa `webview.View`, criada à parte do elemento, como a câmera no Vulkan: ela só é criada de verdade quando aparece na tela e continua viva se a tela mudar com `Navigate`.
```go
view := webview.New("exemplo.com", &webview.Options{Allow: []string{"exemplo.com", "*.exemplo.com"}})
view.OnMessage(func(msg string) { /* o JS chamou window.gui.send(msg) */ })

app.WebView(nil).Apply(view) // sem Height, ocupa o resto da janela
```
Para site virar app, `Allow` prende a janela aos hosts do site; `view.Send(msg)` chama `window.gui.onmessage` na página, e `view.Eval(js)` roda JS. Veja `cmd/browser` para um navegador mínimo.

Limites: o navegador é um widget nativo por cima do desenho da janela, então `BorderRadius` e `ZIndex` não valem para ele e nenhum elemento pode ficar em cima dele.
### 4. Áudio
O pacote `audio` toca arquivos `.wav`, `.mp3` e `.flac` e não depende de Vulkan nem de ter uma janela aberta, mas o engine de som fica no pacote `gui`, então o programa precisa importá-lo (`import _ "github.com/AbsintheLab/gui"` basta). `Load` lê o arquivo na memória (efeitos) e `Stream` lê enquanto toca (músicas longas). Guarde o `*Sound` e chame `Close` ao terminar. O volume é em porcentagem: 100 é o normal.
```go
tiro, err := audio.Load("tiro.wav")
if err != nil {
    panic(err)
}
defer tiro.Close()
tiro.SetVolume(80).Play() // Play sempre recomeça do início

musica, _ := audio.Stream("musica.mp3")
musica.SetLoop(true).Play()
musica.Pause() // Resume continua de onde parou; Stop volta ao início

audio.SetVolume(50) // volume geral
```
Por enquanto não há som posicional (ligado à câmera ou a uma instância do Vulkan) nem vários toques ao mesmo tempo do mesmo `Sound`: um novo `Play` reinicia o anterior.
