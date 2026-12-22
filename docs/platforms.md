# Platforms: write once, run natively everywhere

The goal: one Go program, built per target, running as a native app on desktops, phones, tablets, watches and TVs. The Go API (elements, `Styles`, `Mobile`, pages, input, audio, WebView, Vulkan) is shared; each target gets its own C engine under `engine/`, like `linux_daemon.c` and `windows_daemon.c`. The phone engines share their core, `engine/shared/ui/`: layout, painting order, focus and inputs. Each of them adds the system's window, text and drawing.

## Status and plan per target

"Works" means the target opens a window and runs apps today. "Builds" means the engine is written and compiles, but was not run on a device yet. "Stub" means the package compiles for that target but shows nothing yet. Every API below marked *planned* does not exist yet.

| Target | Engine plan | Status |
|---|---|---|
| Windows | Win32, Direct2D, DirectWrite, WebView2, XInput | works |
| Linux | GTK 3, Cairo, Pango, WebKitGTK, evdev | works |
| macOS | Cocoa (NSView), CoreGraphics/CoreText, WKWebView, MoltenVK for Vulkan | stub |
| [Android](android.md) phone/tablet | an activity with a `Canvas` and Android's text, over JNI; its WebView; Vulkan | works (tested on emulators) |
| Wear OS (watches) | the Android engine; rotary input as scroll | not tested |
| Android TV / Google TV | the Android engine; remote D-pad as focus navigation (already in the engine) | not tested on a TV |
| [iOS/iPadOS](ios.md) | UIKit, CoreGraphics, CoreText, WKWebView; MoltenVK for Vulkan | builds |
| tvOS (Apple TV) | the iOS engine; Siri Remote as focus navigation; no WebView (tvOS has no WebKit) | not started |
| watchOS (Apple Watch) | no UIKit or Metal for apps: frames drawn by a CPU rasterizer into a SwiftUI `Image`; a subset (no WebView, no Vulkan) | not started |
| Samsung (Tizen) and LG (webOS) TVs, browsers | these TVs run web apps only: a WebAssembly build (`GOOS=js GOARCH=wasm`) with a canvas engine | not started |

One Android engine covers phones, tablets, watches and TVs.

## What already serves small and big screens

- `Styles.Mobile`, `gui.Percent`, text wrapping, `Display: "none"` and window scrolling adapt one layout to a phone screen.
- Phones scroll with the finger, keep the content out of notches and system bars (safe areas), and use the text size people chose.
- Keyboard focus navigation: Tab/Shift+Tab, arrows, Enter/Space and Escape, with a focus ring. TV remotes (D-pad + OK) and watch buttons arrive as these keys, so TV and watch apps work without a mouse.

To preview a layout today, size the desktop window like the device: `SetSize(390, 844)` for a phone, `SetSize(1280, 720)` for a TV (drive it with the arrow keys and Enter only), `SetSize(200, 200)` for a watch (it uses the Mobile styles).

Still needed for small and big screens: a watch breakpoint (round screens under ~250 px), a TV-distance text scale and rotary-crown scrolling.

## Build tool

Phones and TVs need packaging that `go build` cannot do. In the folder of the program's main package:
```sh
go run github.com/AbsintheLab/gui/cmd/gui build -target android   # a signed <name>.apk
go run github.com/AbsintheLab/gui/cmd/gui run -target android     # installs it, opens it, shows what it prints
go run github.com/AbsintheLab/gui/cmd/gui build -target ios       # <name>.app, for xtool or Xcode to sign
```
It needs the Android NDK for Android (see [android.md](android.md)), and Xcode's SDK, on a Mac or through xtool on Linux and WSL, for iOS (see [ios.md](ios.md)). It writes the manifest or the Info.plist, the icons and the app's files from an optional `gui.json` next to `main.go`. Every field of it is optional:
```json
{
    "id": "com.example.game",
    "name": "My Game",
    "version": "1.2",
    "build": 7,
    "icon": "icon.png",
    "background": "#0f172a",
    "orientation": "landscape",
    "files": ["sounds", "models/ship.glb"],
    "http": false,
    "permissions": ["VIBRATE"],
    "ios": { "NSCameraUsageDescription": "To scan codes" }
}
```
| Field | What it is | Without it |
|---|---|---|
| `id` | what the system and the stores know the app by; never change it once published | made from the module's path |
| `name` | under the icon | the folder's name |
| `version` | what people see | `1.0` |
| `build` | a number that grows with every release | `1` |
| `icon` | a square PNG, 512 pixels or more | a default icon |
| `background` | the color behind the icon while the app opens (Android) | white |
| `orientation` | `portrait` or `landscape` | as the device is held |
| `files` | files and folders the program opens, relative to `gui.json`; the program finds them by the same paths | none |
| `http` | allow `http://` addresses of other computers in a `WebView` | only `https://` and the device itself |
| `permissions` | Android permissions besides the internet's, as `CAMERA` or in full | none |
| `ios` | more keys for iOS's Info.plist; `null` takes one out | none |

*Planned* (not available yet): `-target tvos|wasm`, and AAB packages for the Play Store.

## Security: Face ID, fingerprint, Windows Hello

*Planned* API (not available yet), the same on every target:
```go
err := gui.Authenticate("Confirm the payment") // nil when the user proved who they are
```
| Target | Backend |
|---|---|
| Android, Wear OS | `BiometricPrompt` (fingerprint, face, device PIN), over JNI |
| iOS, iPadOS, macOS | `LAContext.evaluatePolicy(.deviceOwnerAuthentication)` (Face ID, Touch ID, passcode); `NSFaceIDUsageDescription` in Info.plist |
| Windows | Windows Hello, `UserConsentVerifier` (WinRT) |
| Linux, TVs, browsers | `ErrUnsupported`: no standard system prompt |

Secrets that unlock only after authentication belong in the platform key store (Android Keystore, iOS Keychain, Windows Credential Locker), exposed as `gui.SecureStore`.

## Permissions: camera, location, microphone...

*Planned* API (not available yet):
```go
granted, err := gui.Request(gui.Camera) // asks the user if the platform requires it
```
- Android: runtime permissions (`requestPermissions`) plus `<uses-permission>` in the manifest, which the build tool writes from `gui.json`.
- iOS/iPadOS/tvOS/watchOS: usage strings in Info.plist (`NSCameraUsageDescription`, `NSLocationWhenInUseUsageDescription`...) plus the framework's own request (`AVCaptureDevice.requestAccess`, `CLLocationManager`).
- Windows and Linux: desktop apps do not ask, so `Request` returns `true` at once. Windows privacy settings can still block the camera or location; the device API then reports the error.

## Ads

Ad networks ship native SDKs, so ads are a native view drawn over the window, the way `WebView` already is.
- Phones and tablets: Google AdMob (Google Mobile Ads SDK) for banners, interstitials and rewarded ads, on Android and iOS. It also needs the consent flow (Google UMP for GDPR) and, on iOS, the App Tracking Transparency prompt (`NSUserTrackingUsageDescription`). *Planned* element (not available yet): `app.Ad(&gui.AdOptions{Unit: "ca-app-pub-...", Kind: gui.Banner})`.
- TVs: video ads through the Google IMA SDK (Android TV); AdMob banners are not meant for TV.
- Watches: AdMob does not support Wear OS or watchOS; plan for no ads there.
- Windows and Linux: there is no AdMob for desktop, and Microsoft's ad SDK for apps was discontinued. Options are house ads, sponsorships, or a web ad network whose terms allow showing ads inside an app's `WebView`.

## Order of work

1. The phone engines on real devices, and AAB packages.
2. macOS engine.
3. `gui.Authenticate` and `gui.Request` on Android, iOS and Windows Hello.
4. TalkBack and VoiceOver.
5. Watch and TV polish: watch breakpoint, rotary scroll, TV text scale; tvOS.
6. WebAssembly engine (browsers, Tizen and webOS TVs).
7. Ads on Android and iOS; the watchOS subset.
