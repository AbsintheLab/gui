package main

import (
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"runtime"
	"slices"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/AbsintheLab/gui/engine/android/java"
)

const (
	minSDK    = 24
	targetSDK = 36
)

type abi struct {
	arch   string // GOARCH
	name   string // the folder in the APK, and what a device calls it
	target string // clang's
}

var abis = []abi{
	{"arm64", "arm64-v8a", "aarch64-linux-android"},
	{"amd64", "x86_64", "x86_64-linux-android"},
	{"arm", "armeabi-v7a", "armv7a-linux-androideabi"},
	{"386", "x86", "i686-linux-android"},
}

func buildAndroid(o options) (*config, error) {
	c, err := loadConfig("android", o.pkg)
	if err != nil {
		return nil, err
	}
	c.terminal = o.terminal
	clang, err := findClang()
	if err != nil {
		return nil, err
	}
	key, err := loadKey(o.key)
	if err != nil {
		return nil, err
	}
	if o.out == "" {
		o.out = c.Name + ".apk"
	}
	arch := o.arch
	if arch == "" {
		arch = "arm64"
	}
	var picked []abi
	for _, name := range strings.Split(arch, ",") {
		i := slices.IndexFunc(abis, func(a abi) bool { return a.arch == name })
		if i < 0 {
			return nil, fmt.Errorf("-arch %q: use arm64, amd64, arm or 386", name)
		}
		picked = append(picked, abis[i])
	}

	tmp, err := os.MkdirTemp("", "gui-android-")
	if err != nil {
		return nil, err
	}
	defer os.RemoveAll(tmp)
	libs := make([][]byte, len(picked))
	fails := make([]error, len(picked))
	var wait sync.WaitGroup
	for i, a := range picked {
		wait.Add(1)
		go func() {
			defer wait.Done()
			libs[i], fails[i] = compileAndroid(o.pkg, clang, a, filepath.Join(tmp, a.name))
		}()
	}
	wait.Wait()
	if err := errors.Join(fails...); err != nil {
		return nil, err
	}

	pack := newAPK()
	if err := packAndroid(pack, c); err != nil {
		return nil, err
	}
	for i, a := range picked {
		if err := pack.store("lib/"+a.name+"/libapp.so", libs[i], 16<<10); err != nil {
			return nil, err
		}
	}
	out, err := pack.sign(key)
	if err != nil {
		return nil, err
	}
	if err := os.WriteFile(o.out, out, 0o644); err != nil {
		return nil, err
	}
	fmt.Fprintf(os.Stderr, "%s: %.1f MB\n", o.out, float64(len(out))/1e6)
	return c, nil
}

// compileAndroid builds the program as the library the app's activity loads.
func compileAndroid(pkg, clang string, a abi, dir string) ([]byte, error) {
	out := filepath.Join(dir, "libapp.so")
	cmd := exec.Command("go", "build", "-buildmode=c-shared", "-trimpath",
		"-ldflags=-s -w -extldflags=-Wl,-soname,libapp.so", "-o", out, pkg)
	target := fmt.Sprintf(" --target=%s%d", a.target, minSDK)
	bin, exe := filepath.Split(clang)
	cmd.Env = append(os.Environ(), "GOOS=android", "GOARCH="+a.arch, "CGO_ENABLED=1",
		"CC=\""+clang+"\""+target, "CXX=\""+bin+strings.Replace(exe, "clang", "clang++", 1)+"\""+target,
		"CGO_LDFLAGS=-Wl,-z,max-page-size=16384 "+os.Getenv("CGO_LDFLAGS"))
	if a.arch == "arm" {
		cmd.Env = append(cmd.Env, "GOARM=7")
	}
	cmd.Stdout, cmd.Stderr = os.Stderr, os.Stderr
	if err := cmd.Run(); err != nil {
		return nil, err
	}
	return os.ReadFile(out)
}

// findClang looks for the NDK where Android Studio and its command line tools put it.
func findClang() (string, error) {
	var ndks []string
	for _, name := range []string{"ANDROID_NDK_HOME", "ANDROID_NDK_ROOT", "ANDROID_NDK_LATEST_HOME"} {
		if dir := os.Getenv(name); dir != "" {
			ndks = append(ndks, dir)
		}
	}
	for _, sdk := range androidSDKs() {
		found, _ := filepath.Glob(filepath.Join(sdk, "ndk", "*"))
		slices.SortFunc(found, func(a, b string) int { return compareVersions(filepath.Base(b), filepath.Base(a)) })
		ndks = append(ndks, found...)
		ndks = append(ndks, filepath.Join(sdk, "ndk-bundle"))
	}
	exe := ""
	if runtime.GOOS == "windows" {
		exe = ".exe"
	}
	for _, ndk := range ndks {
		found, _ := filepath.Glob(filepath.Join(ndk, "toolchains", "llvm", "prebuilt", "*", "bin", "clang"+exe))
		if len(found) > 0 {
			return found[0], nil
		}
	}
	return "", errors.New("the Android NDK was not found: install it with Android Studio (SDK Manager, SDK Tools, " +
		"NDK) or from https://developer.android.com/ndk/downloads, and set ANDROID_NDK_HOME to its folder")
}

func androidSDKs() []string {
	var dirs []string
	for _, name := range []string{"ANDROID_HOME", "ANDROID_SDK_ROOT"} {
		if dir := os.Getenv(name); dir != "" {
			dirs = append(dirs, dir)
		}
	}
	home, _ := os.UserHomeDir()
	switch runtime.GOOS {
	case "windows":
		dirs = append(dirs, filepath.Join(os.Getenv("LOCALAPPDATA"), "Android", "Sdk"))
	case "darwin":
		dirs = append(dirs, filepath.Join(home, "Library", "Android", "sdk"))
	default:
		dirs = append(dirs, filepath.Join(home, "Android", "Sdk"), filepath.Join(home, "android-sdk"))
	}
	return dirs
}

func compareVersions(a, b string) int {
	x, y := strings.Split(a, "."), strings.Split(b, ".")
	return slices.CompareFunc(x, y, func(a, b string) int {
		m, _ := strconv.Atoi(a)
		n, _ := strconv.Atoi(b)
		return m - n
	})
}

// packAndroid adds everything but the program: the manifest, the resources, the Java side and the
// app's own files.
func packAndroid(pack *apk, c *config) error {
	pics, err := loadIcons(c.iconFile())
	if err != nil {
		return err
	}

	// The types and entries below are in the order of these ids.
	const (
		mipmap, drawable, xml, styles, colors = 0, 1, 2, 3, 4
	)
	icons := resourceID(mipmap, 0)
	front := resourceID(mipmap, 1)
	banner := resourceID(drawable, 0)
	network := resourceID(xml, 0)
	theme := resourceID(styles, 0)
	back := resourceID(colors, 0)
	table := compileResources(c.ID, []resourceType{
		{"mipmap", []resource{
			{"icon", []resourceValue{{640, 0, "res/icon.png"}, {anyDensity, 26, "res/icon.xml"}}},
			{"icon_front", []resourceValue{{640, 0, "res/icon_front.png"}}},
		}},
		{"drawable", []resource{{"banner", []resourceValue{{320, 0, "res/banner.png"}}}}},
		{"xml", []resource{{"network", []resourceValue{{0, 0, "res/network.xml"}}}}},
		{"style", []resource{{"app", []resourceValue{{0, 0, style{
			parent: 0x01030241, // Theme.Material.Light.NoActionBar
			items:  []attr{{"windowBackground", rgb(c.color())}, {"windowSplashScreenBackground", rgb(c.color())}},
		}}}}}},
		{"color", []resource{{"icon_back", []resourceValue{{0, 0,
			rgb(0xFF000000 | uint32(pics.back.R)<<16 | uint32(pics.back.G)<<8 | uint32(pics.back.B))}}}}},
	})

	layers := el("adaptive-icon", nil,
		el("background", []attr{{"drawable", back}}),
		el("foreground", []attr{{"drawable", front}}))
	local := el("domain-config", []attr{{"cleartextTrafficPermitted", "true"}},
		&node{name: "domain", text: "localhost"}, &node{name: "domain", text: "127.0.0.1"})
	security := el("network-security-config", nil, local)
	if c.HTTP {
		security = el("network-security-config", nil, el("base-config", []attr{{"cleartextTrafficPermitted", "true"}}))
	}

	if err := errors.Join(
		pack.compress("AndroidManifest.xml", compileXML(manifest(c, icons, banner, network, theme))),
		pack.store("resources.arsc", table, 4),
		pack.compress("classes.dex", java.Dex),
		pack.compress("res/icon.xml", compileXML(layers)),
		pack.compress("res/network.xml", compileXML(security)),
		pack.store("res/icon.png", pics.plain, 4),
		pack.store("res/icon_front.png", pics.front, 4),
		pack.store("res/banner.png", pics.banner, 4),
	); err != nil {
		return err
	}
	return c.eachFile(func(path, name string) error {
		data, err := os.ReadFile(path)
		if err != nil {
			return err
		}
		return pack.compress("assets/"+name, data)
	})
}

func manifest(c *config, icon, banner, network, theme reference) *node {
	root := el("manifest", []attr{
		{"package", c.ID},
		{"versionCode", c.Build},
		{"versionName", c.Version},
		{"platformBuildVersionCode", strconv.Itoa(targetSDK)},
	}, el("uses-sdk", []attr{{"minSdkVersion", minSDK}, {"targetSdkVersion", targetSDK}}))

	seen := map[string]bool{}
	for _, p := range append([]string{"INTERNET"}, c.Permissions...) {
		if !strings.Contains(p, ".") {
			p = "android.permission." + p
		}
		if !seen[p] {
			seen[p] = true
			root.kids = append(root.kids, el("uses-permission", []attr{{"name", p}}))
		}
	}
	// A TV or a car has no touch screen, and a phone is no TV.
	for _, f := range []string{"android.hardware.touchscreen", "android.software.leanback", "android.hardware.gamepad"} {
		root.kids = append(root.kids, el("uses-feature", []attr{{"name", f}, {"required", false}}))
	}

	activity := el("activity", []attr{
		{"name", "com.absinthelab.gui.GuiActivity"},
		{"exported", true},
		{"launchMode", 2}, // singleTask
		// Everything the engine lays out again by itself, instead of the system restarting it.
		{"configChanges", hex(0x5000ffff)},
		{"windowSoftInputMode", hex(0x10)}, // adjustResize
	},
		el("meta-data", []attr{{"name", "gui.library"}, {"value", "app"}}),
		el("intent-filter", nil,
			el("action", []attr{{"name", "android.intent.action.MAIN"}}),
			el("category", []attr{{"name", "android.intent.category.LAUNCHER"}}),
			el("category", []attr{{"name", "android.intent.category.LEANBACK_LAUNCHER"}})))
	if c.terminal != 0 {
		activity.kids = append(activity.kids, el("meta-data", []attr{{"name", "gui.terminal"}, {"value", c.terminal}}))
	}
	switch c.Orientation {
	case "portrait":
		activity.attrs = append(activity.attrs, attr{"screenOrientation", 7}) // sensorPortrait
	case "landscape":
		activity.attrs = append(activity.attrs, attr{"screenOrientation", 6}) // sensorLandscape
	}
	root.kids = append(root.kids, el("application", []attr{
		{"label", c.Name},
		{"icon", icon},
		{"roundIcon", icon},
		{"banner", banner},
		{"theme", theme},
		{"networkSecurityConfig", network},
		{"extractNativeLibs", false},
		{"enableOnBackInvokedCallback", true},
		{"resizeableActivity", true},
	}, activity))
	return root
}

// runAndroid builds for the connected device, installs the app, opens it and shows what it prints
// until it ends.
func runAndroid(o options) error {
	adb, err := findADB()
	if err != nil {
		return err
	}
	var device []string
	if o.device != "" {
		device = []string{"-s", o.device}
	}
	run := func(args ...string) (string, error) {
		out, err := exec.Command(adb, append(slices.Clone(device), args...)...).CombinedOutput()
		text := strings.TrimSpace(string(out))
		if err != nil {
			err = fmt.Errorf("adb %s: %s", args[0], text)
		}
		return text, err
	}
	if o.arch == "" {
		name, err := run("shell", "getprop", "ro.product.cpu.abi")
		if err != nil {
			return fmt.Errorf("%w\nconnect a device with USB debugging on, or start an emulator", err)
		}
		i := slices.IndexFunc(abis, func(a abi) bool { return a.name == name })
		if i < 0 {
			return fmt.Errorf("the device's processor (%s) is not supported", name)
		}
		o.arch = abis[i].arch
	}
	if o.out == "" {
		dir, err := os.MkdirTemp("", "gui-android-")
		if err != nil {
			return err
		}
		defer os.RemoveAll(dir)
		o.out = filepath.Join(dir, "app.apk")
	}

	// The program prints into a connection to here: unlike the system's log, it holds what a program
	// says right before it ends.
	terminal, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		return err
	}
	defer terminal.Close()
	o.terminal = terminal.Addr().(*net.TCPAddr).Port
	port := fmt.Sprint("tcp:", o.terminal)
	c, err := buildAndroid(o)
	if err != nil {
		return err
	}
	for _, args := range [][]string{
		{"install", "-r", "-t", o.out},
		{"shell", "am", "force-stop", c.ID},
		{"logcat", "-c"},
		{"reverse", port, port},
	} {
		if _, err := run(args...); err != nil {
			return err
		}
	}
	defer run("reverse", "--remove", port)
	ended := make(chan error)
	go func() {
		app, err := terminal.Accept()
		if err == nil {
			io.Copy(os.Stdout, app)
		}
		ended <- err
	}()
	if _, err := run("shell", "am", "start", "-W", "-n", c.ID+"/com.absinthelab.gui.GuiActivity"); err != nil {
		return err
	}
	terminal.(*net.TCPListener).SetDeadline(time.Now().Add(5 * time.Second))

	// The engine's own warnings, and what Java says when it crashes, are in the system's log.
	log := exec.Command(adb, append(device, "logcat", "-v", "raw", "-s", "gui:W", "AndroidRuntime:E")...)
	log.Stdout, log.Stderr = os.Stderr, os.Stderr
	if err := log.Start(); err != nil {
		return err
	}
	err = <-ended
	time.Sleep(300 * time.Millisecond) // the log's last lines
	log.Process.Kill()
	log.Wait()
	info, _ := run("shell", "dumpsys", "activity", "exit-info", c.ID)
	if err != nil {
		return fmt.Errorf("the app closed as it opened%s; see adb logcat", exitReason(info))
	}
	fmt.Fprintf(os.Stderr, "the app ended%s\n", exitReason(info))
	return nil
}

// exitReason finds why an app ended the last time in what "dumpsys activity exit-info" prints.
func exitReason(info string) string {
	m := regexp.MustCompile(`reason=\d+ \((.*?)\) subreason.*?status=(-?\d+)`).FindStringSubmatch(info)
	if m == nil || m[1] == "EXIT_SELF" && m[2] == "0" {
		return ""
	}
	return ": " + m[1] + ", status " + m[2]
}

func findADB() (string, error) {
	exe := "adb"
	if runtime.GOOS == "windows" {
		exe = "adb.exe"
	}
	for _, sdk := range androidSDKs() {
		path := filepath.Join(sdk, "platform-tools", exe)
		if _, err := os.Stat(path); err == nil {
			return path, nil
		}
	}
	path, err := exec.LookPath("adb")
	if err != nil {
		return "", errors.New("adb was not found: install the Android SDK Platform-Tools and set ANDROID_HOME")
	}
	return path, nil
}
