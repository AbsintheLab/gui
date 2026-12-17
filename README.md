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
- Para usar o pacote `audio`, só é preciso uma saída de som em tempo de execução (nada a instalar para compilar): no Windows, a do próprio sistema; no Linux, PulseAudio/PipeWire ou ALSA. `audio.Load` só valida e decodifica o arquivo (erro se for inválido ou não existir; o caminho é relativo ao diretório atual); a saída de som só é aberta no primeiro `Play`.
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

### 5. Teclado e mouse
Teclado e mouse são consultados em qualquer callback, normalmente no `OnFrame`. O nome de uma tecla é o caractere que ela digita sem modificadores (`"w"`, `"1"`, `","`) ou `space`, `shift`, `ctrl`, `alt`, `enter`, `escape`, `tab`, `backspace`, `delete`, `insert`, `home`, `end`, `pageup`, `pagedown`, `up`, `down`, `left`, `right` e `f1` a `f12`. Os botões do mouse são teclas: `mouseleft`, `mouseright` e `mousemiddle`. Um nome que não existe dá `panic`.
```go
mouse := app.Mouse()
app.OnFrame(func(dt float64) {
    if app.Key("w").Pressed() { /* segurando */ }
    if app.Key("space").Click() { /* uma vez por aperto */ }
    if app.Key("e").Hold(time.Second) { /* segurou por 1s */ }

    x, y := mouse.Position() // a partir do canto superior esquerdo da janela
    dx, dy := mouse.Move()   // movimento desde a última chamada
    _, roda := mouse.Scroll() // positivo rola para baixo
    _, _, _, _, _ = x, y, dx, dy, roda
})
```
`mouse.Lock()` esconde o cursor e o prende na janela, para câmeras; `Escape` solta. O que é digitado num `Input` focado não conta como tecla.

### 6. Controles
`app.Gamepad(0)` a `app.Gamepad(3)` são consultados como o teclado, e os botões têm `Pressed`, `Click` e `Hold`. Os botões são `a`, `b`, `x`, `y` (posições do Xbox), `lb`, `rb`, `lt`, `rt` (os gatilhos como botão), `back`, `start`, `ls`, `rs` (cliques dos sticks), `up`, `down`, `left` e `right` (direcional). Um nome que não existe dá `panic`.
```go
pad := app.Gamepad(0)
app.OnFrame(func(dt float64) {
    if pad.Key("a").Click() { pular() }
    if pad.Key("start").Hold(time.Second) { sair() }

    x, y := pad.LeftStick()   // -1 a 1; direita e baixo são positivos
    rx, ry := pad.RightStick()
    lt, rt := pad.Triggers()  // 0 a 1
    conectado := pad.Connected()
    _, _, _, _, _, _, _ = x, y, rx, ry, lt, rt, conectado
})
```
Os sticks já vêm com zona morta. Quando a janela perde o foco, todos os botões são soltos e sticks e gatilhos zeram; um botão ainda segurado na volta só conta depois de apertado de novo. O controle pode ser ligado e desligado com a janela aberta.

- Windows: XInput, só controles compatíveis com Xbox. DualSense e outros não aparecem.
- Linux: evdev (`/dev/input`), com o mapeamento dos controles Xbox; em outros controles `x` e `y` podem vir trocados. O usuário precisa de permissão de leitura no dispositivo, que uma sessão de desktop normalmente já dá; se não der, entre no grupo `input`.

### 7. Janela: tela cheia, sem barra e transparente
```go
app := gui.New().SetFrameless(true).SetTransparent(true)

barra := app.Nav(&gui.Styles{Height: 40, BackgroundColor: "#202124ee", Color: "#fff", Drag: true})
barra.Button(nil).SetText("—").OnClick(app.Minimize)
barra.Button(nil).SetText("▢").OnClick(app.Maximize)
barra.Button(nil).SetText("✕").OnClick(app.Close)

app.Button(nil).SetText("tela cheia").OnClick(func() { app.SetFullscreen(!app.Fullscreen()) })
app.Start()
```
- `SetFullscreen(true)` cobre o monitor inteiro, inclusive a barra de tarefas, e pode ser chamado antes do `Start` ou com a janela aberta. Nenhuma tecla sai sozinha: se quiser `Escape` ou `F11`, trate no `OnFrame`.
- `SetFrameless(true)` tira a barra de título e as bordas que o sistema coloca. A janela continua redimensionando pelas bordas. `Styles{Drag: true}` faz o elemento (e o que está dentro dele, menos botões e inputs) mover a janela; duplo clique nele maximiza. No estilo do `App`, o fundo todo arrasta.
- `SetTransparent(true)` deixa o desktop aparecer conforme o alfa das cores: sem `BackgroundColor` o fundo fica invisível, com `#00000080` fica escurecido. As áreas invisíveis continuam recebendo os cliques. No Linux precisa de um desktop com composição; sem ela a janela fica opaca.
- `SetFrameless` e `SetTransparent` valem a partir do `Start`.
- Um `WebView` é sempre opaco, e nas bordas cobertas por ele a janela sem barra não redimensiona.
