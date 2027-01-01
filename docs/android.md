# Android

The Android engine (`engine/android_daemon.c`, `engine/android/`) draws with the system's own canvas and text, and has the same features as the Windows and Linux engines:
- layout, styles, fonts, images, `Mobile`, hover, text wrapping and z-index;
- inputs that use the system keyboard, with accents, emoji, its suggestions and Paste (hold a finger on the input);
- `WebView` (the system's), `audio`, gamepads, `Vulkan()` and Async tasks.

It needs Android 7 (API 24) or newer. It was tested on phone emulators with Android 7, 10 and 16, with a virtual keyboard, mouse, gamepad and TV remote. On real devices it still has to be.

## Build and run

You need Go and the Android NDK: install it from Android Studio (SDK Manager, SDK Tools, NDK) or download it from https://developer.android.com/ndk/downloads and set `ANDROID_NDK_HOME` to its folder. Gradle, the JDK and Android Studio itself are not needed.

In the folder of the program's main package:
```sh
go run github.com/AbsintheLab/gui/cmd/gui build -target android   # writes <name>.apk
go run github.com/AbsintheLab/gui/cmd/gui run -target android     # installs it, opens it, shows what it prints
```
`run` also needs `adb` (the SDK's Platform-Tools) and a device: an emulator, or a phone with USB debugging on. It shows everything the program prints, a panic included, until the app ends, and then why it ended (Android 11 and newer).

`build` compiles for `arm64`, which is what phones have. Use `-arch arm64,arm` to include old phones, or `-arch amd64` for an emulator; `run` asks the device.

The app's name, id, icon, files and permissions come from an optional `gui.json` next to `main.go`: see [the build tool](platforms.md#build-tool).

## Releases

Apps are signed with a debug key of your computer (`gui/debug.pem` in your user's configuration folder). For a release, make a key once, keep it safe and use it for every version, because Android only updates an app with one signed by the same key:
```sh
go run github.com/AbsintheLab/gui/cmd/gui key release.pem
go run github.com/AbsintheLab/gui/cmd/gui build -target android -arch arm64,arm -key release.pem
```
Raise `build` in `gui.json` on every release.

The APK installs directly and on stores that take APKs. The Play Store only takes new apps as AAB, which the tool does not make yet.

## What is different on a phone

- A tap clicks where the finger lifts, if it lifts on the element it went down on. Hover styles show while the finger is down. Dragging scrolls the page.
- The content stays out of the status bar, the camera cutout and the navigation bar, and the focused input scrolls above the keyboard. The background is drawn behind all of them, and the bars' icons turn light or dark to contrast with it.
- The text has the size people chose in the system's settings, and follows it when it changes. Before Android 9, a `FontWeight` of 600 or more is bold and the others are normal.
- Back (button or gesture) goes to the previous page, like `app.Back`. On the first page it leaves the app, which Android 12 and newer keep in the background as it was.
- `app.Minimize` goes to the home screen, `app.Close` ends the app and `SetFullscreen` hides the system's bars. `SetSize`, `Maximize`, `SetFrameless` and `SetTransparent` do nothing.
- In the background `audio` pauses and Vulkan views stop drawing. Async tasks go on until Android ends the process, which it may do at any time and without telling: save things as they change, not after `Start`.
- With a mouse, a keyboard, a TV remote or a gamepad, the app works as on a desktop. The remote's arrows move the keyboard focus.
- On a touch screen, `mouse.Lock()` turns finger movement into `mouse.Move()` instead of taps and scrolling, for camera controls.

## Files and logs

- The program runs in a folder of its own, where it can read and write. The files listed in `gui.json` are copied there once for every version of the app, so `audio.Load("sounds/shot.wav")` works as on the computer. A new version overwrites them: write your data to other names.
- `os.UserHomeDir`, `os.UserConfigDir`, `os.UserCacheDir` and `os.TempDir` are folders of the app, erased when it is uninstalled.
- What the program prints goes to the system's log, and so does a panic: `adb logcat -s gui Go`. The last lines before an `os.Exit` may be lost there, but not with `gui run`.

## WebView

- Addresses with `http://` only load from the device itself (`localhost`), unless `gui.json` has `"http": true`.
- Links outside `Allow`, and `mailto:`, `tel:`, `sms:` and `geo:` links, open in the app that handles them.
- `Profile` and `Private` need a recent WebView, which devices get through the Play Store. Without it the view uses the default storage, and says so in the log.
- Pages cannot download files or use the camera, the microphone and the location yet.

## Changing the Java side

Part of the engine has to be Java (`engine/android/java`): the activity, the views and the text input. Its compiled form, `classes.dex`, is in the repository, so building apps does not need a JDK. After changing a `.java` file, run `engine/android/java/build.sh`, which needs a JDK and the SDK's build tools.

## Still missing

- TalkBack (the screen reader) does not see the elements.
- AAB packages, for the Play Store.
- Asking for permissions while the app runs: `permissions` in `gui.json` only declares them.
- Watches: round screens and the crown have no support.
