# Platforms: write once, run natively everywhere

The goal: one Go program, built per target, running as a native app on desktops, phones, tablets, watches and TVs. The Go API (elements, `Styles`, `Mobile`, pages, input, audio, WebView, Vulkan) is shared; each target gets its own C engine under `engine/`, like `linux_daemon.c` and `windows_daemon.c` today.

## Status and plan per target

"Works" means the target opens a window and runs apps today. "Stub" means the package compiles for that target but shows nothing yet. Every API below marked *planned* does not exist yet.

| Target | Engine plan | Status |
|---|---|---|
| Windows | Win32, Direct2D, DirectWrite, WebView2, XInput | works |
| Linux | GTK 3, Cairo, Pango, WebKitGTK, evdev | works |
| macOS | Cocoa (NSView), CoreGraphics/CoreText, WKWebView, MoltenVK for Vulkan | stub |
| Android phone/tablet | NativeActivity, ANativeWindow, Vulkan (or a CPU rasterizer onto `ANativeWindow_lock` first), Android WebView over JNI | stub |
| Wear OS (watches) | the Android engine; rotary input as scroll | stub |
| Android TV / Google TV | the Android engine; remote D-pad as focus navigation (already in the engine) | stub |
| iOS/iPadOS | UIKit, CAMetalLayer, CoreText, WKWebView; Go linked with `-buildmode=c-archive` | stub |
| tvOS (Apple TV) | the iOS engine; Siri Remote as focus navigation; no WebView (tvOS has no WebKit) | not started |
| watchOS (Apple Watch) | no UIKit or Metal for apps: frames drawn by a CPU rasterizer into a SwiftUI `Image`; a subset (no WebView, no Vulkan) | not started |
| Samsung (Tizen) and LG (webOS) TVs, browsers | these TVs run web apps only: a WebAssembly build (`GOOS=js GOARCH=wasm`) with a canvas engine | not started |

One Android engine covers phones, tablets, watches and TVs, so it gives the most reach per line of C and comes first.

## What already serves small and big screens

- `Styles.Mobile`, `gui.Percent`, text wrapping, `Display: "none"` and window scrolling adapt one layout to a phone screen.
- Keyboard focus navigation: Tab/Shift+Tab, arrows, Enter/Space and Escape, with a focus ring. TV remotes (D-pad + OK) and watch buttons arrive as these keys, so TV and watch apps work without a mouse.

To preview a layout today, size the desktop window like the device: `SetSize(390, 844)` for a phone, `SetSize(1280, 720)` for a TV (drive it with the arrow keys and Enter only), `SetSize(200, 200)` for a watch (it uses the Mobile styles).

Still needed for small and big screens: a watch breakpoint (round screens under ~250 px), a TV-distance text scale, rotary-crown scrolling, touch drag scrolling and safe-area insets (notches, round edges).

## Build tool

Phones and TVs need packaging that `go build` cannot do. *Planned* (not available yet): `go run github.com/AbsintheLab/gui/cmd/gui build -target android|ios|tvos|wasm`, which
- cross-compiles with the platform toolchain (Android NDK clang; Xcode on a Mac for Apple targets),
- writes the manifest or Info.plist (permissions, TV/watch features, icons) from a small `gui.json` next to `main.go`,
- signs and packages the APK/AAB or the Xcode project.

Apple targets can only be built and signed on macOS with Xcode.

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

1. Android engine (phones, tablets, Wear OS, Android TV) and `gui build -target android`.
2. `gui.Authenticate` and `gui.Request` on Android and Windows Hello.
3. Watch and TV polish: watch breakpoint, rotary scroll, TV text scale, safe areas.
4. iOS/iPadOS and tvOS engine (needs a Mac to build).
5. WebAssembly engine (browsers, Tizen and webOS TVs).
6. Ads on Android and iOS; the watchOS subset.
