# iOS and iPadOS

The iOS engine (`engine/iphone_daemon.m`, `engine/ios/`) draws with UIKit, CoreGraphics and CoreText, and has the same features as the Windows and Linux engines:
- layout, styles, fonts, images, `Mobile`, hover, text wrapping and z-index;
- inputs that use the system keyboard, with accents, IMEs, dictation and Paste;
- `WebView` (WKWebView), `audio`, gamepads (GameController) and Async tasks;
- `Vulkan()`, when the app bundles MoltenVK (see below).

This version of the engine builds, but it still has to be tested on a device.

Touch works like the rest of the system. A tap clicks where the finger lifts, if it lifts on the element it went down on. Hover styles show while the finger is down. Dragging scrolls the page, and the page keeps moving after the finger lets go. A tap on the status bar goes back to the top. A swipe from the left edge goes to the previous page, like `app.Back`. The content stays out of the notch, the rounded corners and the home indicator (the safe area), and the focused input scrolls above the keyboard.

An iPad with a keyboard, mouse or trackpad also gets:
- keys for `app.Key` and Tab focus navigation;
- hover styles that follow the pointer, and the text beam over inputs;
- scrolling with the trackpad or wheel;
- `mouse.Lock()`, which holds the pointer while the app is full screen.

On a touch screen, a locked mouse turns finger movement into `mouse.Move()` instead of taps and scrolling, for camera controls.

Differences from the desktop:
- `Start` never returns: iOS ends the app itself. Code after `Start` does not run.
- `Start` must be called from `main`. The package keeps `main` on the first thread, which UIKit requires.
- iOS apps cannot close, minimize or maximize themselves, so those window commands do nothing. `SetFullscreen` hides the status bar and the home indicator.
- The status bar text turns light or dark to contrast with the app's background color.
- The text has the size and weight people chose in the system's settings (Dynamic Type), and follows them when they change.
- `audio` plays along with other apps' music and obeys the silent switch. It stops in the background, and during calls.

## Files and logs

- The program runs in a folder of its own (Application Support), where it can read and write. The files listed in `gui.json` are copied there once for every version of the app, so `audio.Load("sounds/shot.wav")` works as on the computer. A new version overwrites them: write your data to other names.
- What the program prints goes to the system's log. Read it with `idevicesyslog` or, on a Mac, with the Console app, filtering by the app's name.
- If the app panics, the next run prints that panic first.

## Building

`gui build -target ios` makes the `.app`, on Linux, on WSL or on a Mac:
```sh
go run github.com/AbsintheLab/gui/cmd/gui build -target ios   # writes <name>.app
```
The app's name, id, icon and files come from an optional `gui.json` next to `main.go`: see [the build tool](platforms.md#build-tool). The app is not signed: iOS only opens it after the tool that installs it signs it.

### Without a Mac (Linux or WSL), with xtool

[xtool](https://github.com/xtool-org/xtool) installs the iOS SDK on Linux from a downloaded Xcode, and it signs and installs apps with a free Apple ID.

1. Install Go, clang and lld, Swift 6, and xtool. Then run `xtool setup` (it asks for your Apple ID and the path of `Xcode.xip`).
2. Build the app with the command above.
3. Plug in the iPhone, turn on Developer Mode, and run `xtool install <name>.app`, which signs and installs the app. The first time, trust the developer profile on the iPhone, in Settings > General > VPN & Device Management.

From WSL, the iPhone can stay connected to Windows. Run Apple Devices (Microsoft Store), which serves usbmuxd on `127.0.0.1:27015`. Forward that port to the WSL network with `netsh interface portproxy`. Then run `export USBMUXD_SOCKET_ADDRESS=<windows-ip>:27015` in WSL. Passing the USB device through to WSL with usbipd does not work: usbmuxd fails with "message was too large".

### On a Mac

The same command uses Xcode's compiler (not tested yet). Then sign the `.app` with `codesign`, or wrap it in an Xcode project.

## Vulkan

iOS has no Vulkan of its own. To show `Vulkan()` views, put `MoltenVK.xcframework` (or `MoltenVK.framework`), from the Vulkan SDK or the MoltenVK releases, next to `gui.json`: the build tool puts it in the app. Without it the views stay empty, as on a desktop without a Vulkan driver.

## WebView

- Addresses with `http://` only load from the local network, unless `gui.json` has `"http": true`.
- `Profile` needs iOS 17. Before it the view uses the default storage, and says so in the log.
- A page that uses the camera or the microphone needs `NSCameraUsageDescription` or `NSMicrophoneUsageDescription` in `gui.json`'s `ios`.

## Still missing

- VoiceOver (the screen reader) does not see the elements.
- tvOS: it needs a build of this engine without WebKit, with the Siri Remote as focus navigation.
- Several windows on an iPad (multiple scenes): the app has one window.
