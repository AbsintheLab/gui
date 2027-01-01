# AbsintheLab/Gui
<p align="center">
    <img src="./img/gopher.png" alt="gopher" width="400">
</p>

A small native GUI library for Go: one API, a C engine per platform, no browser runtime unless you ask for one. Layouts work like simple HTML/CSS (block and inline flow, padding, margins, borders, hover), and the same layout adapts to a phone-sized window with `Styles.Mobile`.

## Requirements

- Go 1.24.4 or newer.
- A C compiler, because the package uses cgo:
  - Windows: MSYS2 or MinGW-w64 with `gcc` on the PATH (check with `gcc --version`). The Vulkan headers ship with the repository. To use `Vulkan()`, the graphics driver must support Vulkan (`vulkan-1.dll`); without it the element stays empty.
  - Linux: `gcc`, `pkg-config` and GTK 3 (Debian/Ubuntu: `sudo apt install build-essential pkg-config libgtk-3-dev`). The Vulkan headers ship with the repository. Works on X11 and Wayland. A Vulkan driver is only needed at run time to use `Vulkan()`; without it the element stays empty.
- To use `WebView()`, the system browser engine must exist at run time (nothing to install to build): on Windows, the WebView2 Runtime (included in Windows 11 and up-to-date Windows 10); on Linux, WebKitGTK (Debian/Ubuntu: `sudo apt install libwebkit2gtk-4.1-0`). Without it the element stays empty and the reason is printed to stderr.
- To use the `audio` package, only a sound output is needed at run time (nothing to install to build): on Windows, the system's own; on Linux, PulseAudio/PipeWire or ALSA.
- Platforms: Windows, Linux and Android open a window and show `Vulkan()` and `WebView()`. The iOS engine builds but was not tested on a device yet, and macOS compiles but does not display anything. See [Phones](#phones), and [docs/platforms.md](docs/platforms.md) for the plan for watches and TVs, biometrics, permissions and ads.

The first build compiles the C engine and takes about a minute; later builds are cached and take about a second.

## Quick start

### 1. Install the package
```bash
go get github.com/AbsintheLab/gui
```

### 2. A first window
```go
package main

import "github.com/AbsintheLab/gui"

func main() {
    app := gui.New().SetTitle("Hello").SetSize(800, 600)

    count := 0
    app.Text(nil).Bind(&count) // redraws by itself when count changes
    app.Button(&gui.Styles{MarginLeft: 8}).SetText("+1").OnClick(func() { count++ })

    app.Start() // blocks until the window closes
}
```

## Layout and styles

Every element takes a `*gui.Styles` (or `nil`). Sizes are logical pixels; `0` means automatic.

- Containers: `Div`, `Main`, `Aside`, `Nav`, `Section`, `Footer`. They are `block` by default (full width, one per line).
- Content: `Text`, `Button`, `Input`, `Image`, `Vulkan`, `WebView`. They are `inline` by default (side by side, wrapping to the next line when they do not fit).
- `Display` is `"block"`, `"inline"` or `"none"` (takes no space and is not drawn, with everything inside it).
- Box: `Width`, `Height`, `MinWidth`, `MinHeight`, `MaxWidth`, `MaxHeight`, `PaddingTop/Right/Down/Left`, `MarginTop/Right/Down/Left` (margins may be negative), `BorderSize`, `BorderColor`, `BorderRadiusUpLeft/UpRight/DownLeft/DownRight`. A container whose `Height` or `MaxHeight` is too small for its content cuts it at the border.
- Text: `Color`, `FontSize` and `FontWeight` (100 to 900; 400 is normal and 700 bold), all inherited by children, so the window's style sets them for the whole app. The font is the system's, and `FontSize` also follows the text size chosen in the system.
- Paint: `BackgroundColor`. Colors are `#RGB`, `#RGBA`, `#RRGGBB`, `#RRGGBBAA`, `transparent` or a basic name such as `white`.
- `ZIndex`, `Cursor` (`pointer`, `text`, `move`...), `Drag` (see the window section) and `Hover`, a style merged on top while the pointer is over the element.
- `app.SetStyle(...)` styles the window itself: its background and padding.

Invalid values (a bad color, a negative size, NaN) panic when the element is created, with the field's name in the message. A negative `Width`, `MinWidth` or `MaxWidth` is a percentage: write it with `gui.Percent`.

```go
card := &gui.Styles{
    BackgroundColor: "#ffffff", PaddingTop: 12, PaddingDown: 12, PaddingLeft: 16, PaddingRight: 16,
    BorderSize: 1, BorderColor: "#ddd", BorderRadiusUpLeft: 8, BorderRadiusUpRight: 8,
    BorderRadiusDownLeft: 8, BorderRadiusDownRight: 8, MarginDown: 8,
    Hover: &gui.Styles{BorderColor: "#4a90d9"},
}
box := app.Div(card)
box.Text(&gui.Styles{Display: "block"}).SetText("Title")
box.Text(nil).SetText("Body")
```

## Responsive layouts: one app for desktop and phone

Three tools turn a desktop layout into a phone layout without a second UI:

- `gui.Percent(p)` gives a `Width`, `MinWidth` or `MaxWidth` that is `p` percent of the parent's content width (for top-level elements, the window minus its padding). Two inline elements of `Percent(50)` share a line.
- `Styles.Mobile` is a style merged on top while the window is at most `gui.MobileWidth` (600) logical pixels wide. It switches live while the window is resized, without rebuilding the page, and works on the window's own style too. A `Hover` inside `Mobile` applies on top of the element's `Hover`.
- The window scrolls vertically with the mouse wheel or touchpad when its content is taller than the window. `app.Mouse().Scroll()` still reports the wheel.
- A `Text` wider than its line wraps at word boundaries, so paragraphs fit a narrow screen.
- `Mobile: &gui.Styles{Display: "none"}` hides a desktop-only element (a sidebar) on a phone; `Display: "none"` with `Mobile: &gui.Styles{Display: "block"}` shows a phone-only one.

```go
app := gui.New().SetSize(1024, 700)
app.SetStyle(&gui.Styles{PaddingLeft: 40, PaddingRight: 40,
    Mobile: &gui.Styles{PaddingLeft: 8, PaddingRight: 8}})

column := gui.Styles{
    Display: "inline", Width: gui.Percent(50),         // two columns on a desktop
    Mobile:  &gui.Styles{Width: gui.Percent(100)},     // stacked on a phone
}
app.Div(&column).Text(nil).SetText("Left")
app.Div(&column).Text(nil).SetText("Right")
app.Start()
```

Test the phone layout on a desktop with `SetSize(390, 844)` or by making the window narrow. A `Mobile` field set to `0` does not clear the desktop value (zero means "not set"); use another value, such as `Percent(100)` for a width.

## Phones

The same program becomes an Android or iOS app with the `gui` tool, run in the folder of its main package:
```bash
go run github.com/AbsintheLab/gui/cmd/gui run -target android    # installs it on the connected phone or emulator and opens it
go run github.com/AbsintheLab/gui/cmd/gui build -target android  # writes the APK
go run github.com/AbsintheLab/gui/cmd/gui build -target ios      # writes the .app, on a Mac, Linux or WSL
```
An optional `gui.json` next to `main.go` gives the app its name, icon, id and the files it opens. What each system needs to build, and how apps behave on it, is in [docs/android.md](docs/android.md) and [docs/ios.md](docs/ios.md).

## Pages, components and state

```go
app.Page("/", func(c *gui.Container) {
    c.Text(nil).SetText("Home")
    c.Button(nil).SetText("Settings").OnClick(func() { c.Navigate("/settings") })
})
app.Page("/settings", func(c *gui.Container) {
    c.Button(nil).SetText("Back").OnClick(c.Back)
})
```
- The window opens on `"/"` or, without it, on the first page registered. Elements added straight to the `App` show on every page, before the page's own.
- `Navigate(path)` rebuilds the window with that page and returns an error at once for an unknown path. State declared inside a page function starts over on every visit.
- `c.Use(component...)` runs reusable `func(c *gui.Container)` components; each call has its own state.
- Elements can be added in any callback after `Start`, and `Clear()` empties a container; the window updates when the callback returns and keeps the page's state, Async tasks, scroll and focus. For a list that changes, `Clear` it and add the items again from your data.
- Inside a page or component, `c.Async` and `c.Do` are `app.Async` and `app.Do`.
- `SetStyle(&gui.Styles{...})` on a Div, Text, Button or Input replaces its style at any time, for example to show and hide it with `Display: "none"`. Writing to the `Style` field directly after `Start` is not seen.

Callbacks (`OnClick`, `OnChange`, `OnFrame`, `Async`) all run on one goroutine, so they never race each other and must not block: a `time.Sleep` there freezes the UI. To change state from another goroutine, wrap the change in `app.Do(func() { ... })`.

- `Text.Bind(&value)` shows a variable (`string`, ints, uints, floats, `bool`, `time.Duration`...) and redraws when it changes after a callback. `Text.SetText`, `Button.SetText` and `Input.SetValue` update the screen at any time.
- `Input` has `SetPlaceholder`, `SetValue`, `Value()`, `OnChange(func(value string))` and `OnSubmit(func(value string))`, which runs on Enter or on the Done key of a phone's keyboard.

### Async tasks
```go
app.Async(func() { tick++ }).Every(time.Second)      // repeat; the first run is immediate
app.Async(load).Wait()                               // the next run waits for this one to end
app.Async(remind).At(time.Now().Add(time.Minute))   // at given times
```
Declared inside a `Page`, a task runs only while that page is shown and starts over on every visit; declared on the `App`, it runs while the window is open. `Every` repeats at most every 1 ms, and ticks missed while the UI was busy are merged into one.

### Frames
`app.OnFrame(func(dt float64) { ... })` runs every frame with the seconds since the previous one (60 per second by default). `app.SetFPS(n)` changes the rate and caps continuous redraws of Vulkan views; `0` follows the display. An idle window without `OnFrame` or Vulkan views uses no CPU.

## Images
`Image()` shows an `image.Image`, so any Go decoder works:
```go
import (
    "image"
    _ "image/png" // one for each format: image/jpeg, image/gif...
)

file, err := os.Open("logo.png")
if err != nil {
    panic(err)
}
logo, _, err := image.Decode(file)
file.Close()
if err != nil {
    panic(err)
}
app.Image(&gui.Styles{Width: 120}).SetImage(logo)
```
- With only a `Width` or only a `Height` the picture keeps its proportions; without either, it has a logical pixel for each of its own, or less if the line has no room. With both it covers the box and what sticks out is cut, which together with `BorderRadius...` makes a round avatar.
- `SetImage` copies the pixels. Decode a file once and give the same `image.Image` to every element that shows it: they share the copy. After drawing on the image, call `SetImage` again on the same element.

## WebView
`WebView()` shows a website inside the window with the system's own browser engine (WebView2 on Windows, WebKitGTK on Linux, the system's WebView on Android, WKWebView on iOS). The page lives in a `webview.View`, created apart from the element, like the camera of a Vulkan view: it is only created for real when it appears on screen, and stays alive if the page changes with `Navigate`.
```go
view := webview.New("example.com", &webview.Options{Allow: []string{"example.com", "*.example.com"}})
view.OnMessage(func(msg string) { /* the page called window.gui.send(msg) */ })

app.WebView(nil).Apply(view) // without a Height it fills the rest of the window
```
To turn a website into an app, `Allow` keeps the window on the site's hosts; `view.Send(msg)` calls `window.gui.onmessage` in the page, and `view.Eval(js)` runs JavaScript.

Limits: the browser is a native widget above the window's drawing, so `BorderRadius` and `ZIndex` do not apply to it and no element can be drawn over it.

## Audio
The `audio` package plays `.wav`, `.mp3` and `.flac` files and needs neither Vulkan nor an open window, but the sound engine lives in the `gui` package, so the program must import it (`import _ "github.com/AbsintheLab/gui"` is enough). `Load` reads the whole file into memory (sound effects) and `Stream` reads it while it plays (long music). Keep the `*Sound` and call `Close` when done. Volume is a percentage: 100 is normal.
```go
shot, err := audio.Load("shot.wav") // the path is relative to the working directory
if err != nil {
    panic(err)
}
defer shot.Close()
shot.SetVolume(80).Play() // Play always restarts from the beginning

music, _ := audio.Stream("music.mp3")
music.SetLoop(true).Play()
music.Pause() // Resume continues where it stopped; Stop goes back to the start

audio.SetVolume(50) // master volume
```
`Load` only validates and decodes the file; the sound output opens on the first `Play`. There is no positional sound yet, and one `Sound` plays once at a time: a new `Play` restarts it.

## Keyboard and mouse
Keyboard and mouse are read from any callback, usually `OnFrame`. A key's name is the character it types without modifiers (`"w"`, `"1"`, `","`) or `space`, `shift`, `ctrl`, `alt`, `enter`, `escape`, `tab`, `backspace`, `delete`, `insert`, `home`, `end`, `pageup`, `pagedown`, `up`, `down`, `left`, `right` and `f1` to `f12`. Mouse buttons are keys: `mouseleft`, `mouseright` and `mousemiddle`. An unknown name panics.
```go
mouse := app.Mouse()
app.OnFrame(func(dt float64) {
    if app.Key("w").Pressed() { /* held down */ }
    if app.Key("space").Click() { /* once per press */ }
    if app.Key("e").Hold(time.Second) { /* held for 1s */ }

    x, y := mouse.Position()   // from the window's top-left corner
    dx, dy := mouse.Move()     // movement since the last call
    _, wheel := mouse.Scroll() // positive scrolls down
    _, _, _, _, _ = x, y, dx, dy, wheel
})
```
### Keyboard focus (TV remotes, watches, accessibility)
Without a mouse, Tab and Shift+Tab move the focus through buttons (with or without `OnClick`) and inputs in order, the arrow keys move it to the nearest one in that direction, Enter or Space clicks the focused button and Escape lets go. A ring marks the focused button, and the window scrolls to keep it visible. While a button has the focus, these keys go to it and not to `app.Key`; clicking with the mouse ends keyboard focus.

`mouse.Lock()` hides the cursor and keeps it in the window, for cameras; `Escape` releases it. Typing into a focused `Input` does not count as key presses. Use `Click` for short taps: `Pressed` can miss a press shorter than a frame.

## Gamepads
`app.Gamepad(0)` to `app.Gamepad(3)` are read like the keyboard, and buttons have `Pressed`, `Click` and `Hold`. Buttons are `a`, `b`, `x`, `y` (Xbox positions), `lb`, `rb`, `lt`, `rt` (triggers as buttons), `back`, `start`, `ls`, `rs` (stick clicks), `up`, `down`, `left` and `right` (d-pad). An unknown name panics.
```go
pad := app.Gamepad(0)
app.OnFrame(func(dt float64) {
    if pad.Key("a").Click() { jump() }
    if pad.Key("start").Hold(time.Second) { quit() }

    x, y := pad.LeftStick()   // -1 to 1; right and down are positive
    rx, ry := pad.RightStick()
    lt, rt := pad.Triggers()  // 0 to 1
    connected := pad.Connected()
    _, _, _, _, _, _, _ = x, y, rx, ry, lt, rt, connected
})
```
Sticks come with a dead zone. When the window loses focus, every button is released and sticks and triggers go to zero; a button still held on return only counts after it is pressed again. Pads can be plugged in and out while the window is open.

- Windows: XInput, Xbox-compatible pads only. DualSense and others do not show up.
- Android and iOS: the pads the system supports (Xbox, PlayStation and others), over Bluetooth or USB.
- Linux: evdev (`/dev/input`), with the Xbox pad mapping; on other pads `x` and `y` may be swapped. The user needs read permission on the device, which a normal desktop session usually grants; if not, join the `input` group.

## Window: fullscreen, frameless and transparent
```go
app := gui.New().SetFrameless(true).SetTransparent(true)

bar := app.Nav(&gui.Styles{Height: 40, BackgroundColor: "#202124ee", Color: "#fff", Drag: true})
bar.Button(nil).SetText("—").OnClick(app.Minimize)
bar.Button(nil).SetText("▢").OnClick(app.Maximize)
bar.Button(nil).SetText("✕").OnClick(app.Close)

app.Button(nil).SetText("fullscreen").OnClick(func() { app.SetFullscreen(!app.Fullscreen()) })
app.Start()
```
- `SetFullscreen(true)` covers the whole monitor, taskbar included, and can be called before `Start` or while the window is open. No key leaves it by itself: handle `Escape` or `F11` in `OnFrame` if you want that.
- `SetFrameless(true)` removes the title bar and borders the system adds. The window still resizes from its edges. `Styles{Drag: true}` makes the element (and what is inside it, except buttons and inputs) move the window; double-clicking it maximizes. On the `App`'s style, the whole background drags.
- `SetTransparent(true)` lets the desktop show through according to the alpha of the colors: without `BackgroundColor` the background is invisible, with `#00000080` it is darkened. Invisible areas still receive clicks. On Linux it needs a compositing desktop; without one the window stays opaque.
- `SetFrameless` and `SetTransparent` take effect at `Start`.
- A `WebView` is always opaque, and a frameless window does not resize from the edges it covers.
- `SetMinWidth`, `SetMinHeight`, `SetMaxWidth` and `SetMaxHeight` limit how far the user can resize the window.
