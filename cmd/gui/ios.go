package main

import (
	"bytes"
	"encoding/json"
	"encoding/xml"
	"errors"
	"fmt"
	"io/fs"
	"maps"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"slices"
	"strings"
)

const minIOS = "15.0"

// buildIOS makes the app's folder, unsigned: what installs it on an iPhone signs it.
func buildIOS(o options) error {
	if o.arch != "" && o.arch != "arm64" {
		return fmt.Errorf("-arch %q: iOS only has arm64", o.arch)
	}
	c, err := loadConfig("ios", o.pkg)
	if err != nil {
		return err
	}
	cc, sdk, err := findIOS()
	if err != nil {
		return err
	}
	if o.out == "" {
		o.out = c.Name + ".app"
	}
	if err := checkApp(o.out); err != nil {
		return err
	}
	icon, err := openIcon(c.iconFile())
	if err != nil {
		return err
	}
	metal := findMoltenVK(c.dir)
	if metal == "" && usesVulkan(o.pkg) {
		fmt.Fprintln(os.Stderr, "gui: Vulkan() views stay empty without MoltenVK: put MoltenVK.xcframework in "+c.dir+
			" (see docs/ios.md)")
	}

	tmp, err := os.MkdirTemp("", "gui-ios-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(tmp)
	program := filepath.Join(tmp, "program")
	if err := compileIOS(o.pkg, cc, program); err != nil {
		return err
	}

	if err := os.RemoveAll(o.out); err != nil {
		return err
	}
	size := 0
	write := func(name string, data []byte, mode os.FileMode) error {
		size += len(data)
		path := filepath.Join(o.out, filepath.FromSlash(name))
		if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
			return err
		}
		return os.WriteFile(path, data, mode)
	}
	take := func(path, name string) error {
		data, err := os.ReadFile(path)
		if err != nil {
			return err
		}
		return write(name, data, 0o644)
	}

	data, err := os.ReadFile(program)
	if err != nil {
		return err
	}
	exe := executableName(c.Name)
	if err := errors.Join(
		write(exe, data, 0o755),
		write("Info.plist", plist(infoPlist(c, exe, sdk)), 0o644),
		write("PkgInfo", []byte("APPL????"), 0o644),
		write("AppIcon60x60@2x.png", squareIcon(icon, 120), 0o644),
		write("AppIcon60x60@3x.png", squareIcon(icon, 180), 0o644),
		write("AppIcon76x76@2x~ipad.png", squareIcon(icon, 152), 0o644),
		write("AppIcon83.5x83.5@2x~ipad.png", squareIcon(icon, 167), 0o644),
	); err != nil {
		return err
	}
	if metal != "" {
		for _, name := range []string{"MoltenVK", "Info.plist"} {
			if err := take(filepath.Join(metal, name), "Frameworks/MoltenVK.framework/"+name); err != nil {
				return err
			}
		}
	}
	if err := c.eachFile(func(path, name string) error { return take(path, "files/"+name) }); err != nil {
		return err
	}
	fmt.Fprintf(os.Stderr, "%s: %.1f MB\n", o.out, float64(size)/1e6)
	return nil
}

// checkApp makes sure that the only thing replaced at path is an app built before.
func checkApp(path string) error {
	if filepath.Ext(path) != ".app" {
		return fmt.Errorf("-o %s: the name of an iOS app ends in .app", path)
	}
	found, err := os.ReadDir(path)
	if errors.Is(err, fs.ErrNotExist) || err == nil && len(found) == 0 {
		return nil
	}
	if err != nil {
		return err
	}
	if _, err := os.Stat(filepath.Join(path, "Info.plist")); err != nil {
		return fmt.Errorf("%s is in the way: it is not an app", path)
	}
	return nil
}

// executableName is the program's in the app's folder, and what the iPhone's log calls it.
func executableName(name string) string {
	exe := strings.Map(func(r rune) rune {
		if r >= 'a' && r <= 'z' || r >= 'A' && r <= 'Z' || r >= '0' && r <= '9' || r == '-' || r == '_' {
			return r
		}
		return -1
	}, name)
	if exe == "" || strings.EqualFold(exe, "files") || strings.EqualFold(exe, "Frameworks") {
		return "app"
	}
	return exe
}

func compileIOS(pkg, cc, out string) error {
	// Go would compress the debug information, there is none, with a flag Apple's linkers do not know.
	cmd := exec.Command("go", "build", "-trimpath", "-ldflags=-s -w -compressdwarf=false", "-o", out, pkg)
	cmd.Env = append(os.Environ(), "GOOS=ios", "GOARCH=arm64", "CGO_ENABLED=1", "CC="+cc)
	said, err := cmd.CombinedOutput()
	// lld says this on every link; the app works.
	var lines []string
	for line := range strings.Lines(string(said)) {
		if !strings.Contains(line, "does not support linking for platform iOS") {
			lines = append(lines, line)
		}
	}
	if err != nil || slices.ContainsFunc(lines, func(line string) bool { return !strings.HasPrefix(line, "# ") }) {
		fmt.Fprint(os.Stderr, strings.Join(lines, ""))
	}
	return err
}

// findIOS finds a C compiler for iOS, as go build takes it in CC, and the SDK's name. Xcode has them on
// a Mac; elsewhere, xtool makes them from an Xcode that was downloaded.
func findIOS() (cc, sdk string, err error) {
	var flags []string
	switch runtime.GOOS {
	case "darwin":
		xcrun := func(args ...string) string {
			out, _ := exec.Command("xcrun", append([]string{"--sdk", "iphoneos"}, args...)...).Output()
			return strings.TrimSpace(string(out))
		}
		cc, sdk = xcrun("--find", "clang"), xcrun("--show-sdk-path")
		if cc == "" || sdk == "" {
			return "", "", errors.New("the iOS SDK was not found: install Xcode from the App Store and open it once")
		}
		flags = []string{"-arch", "arm64", "-miphoneos-version-min=" + minIOS}
	case "linux":
		home, _ := os.UserHomeDir()
		var bundle string
		for _, dir := range []string{".swiftpm", ".config/swiftpm"} {
			path := filepath.Join(home, dir, "swift-sdks", "darwin.artifactbundle")
			if _, err := os.Stat(path); err == nil {
				bundle = path
				break
			}
		}
		if bundle == "" {
			return "", "", errors.New("the iOS SDK was not found: install xtool and run xtool setup (see docs/ios.md)")
		}
		if cc, err = exec.LookPath("clang"); err != nil {
			return "", "", errors.New("clang was not found: install clang and lld")
		}
		sdk = filepath.Join(bundle, "Developer", "Platforms", "iPhoneOS.platform", "Developer", "SDKs", "iPhoneOS.sdk")
		flags = []string{"-target", "arm64-apple-ios" + minIOS, "-fuse-ld=lld", "-B", filepath.Join(bundle, "toolset", "bin"),
			"-Wno-unused-command-line-argument"}
	default:
		return "", "", errors.New("apps for iOS are built on a Mac, or on Linux or WSL with xtool (see docs/ios.md)")
	}
	quoted := []string{`"` + cc + `"`, "-isysroot", `"` + sdk + `"`}
	for _, f := range flags {
		quoted = append(quoted, `"`+f+`"`)
	}
	return strings.Join(quoted, " "), sdkName(sdk), nil
}

// sdkName is the SDK's as Info.plist has it, like iphoneos18.0.
func sdkName(sdk string) string {
	var settings struct{ CanonicalName string }
	data, err := os.ReadFile(filepath.Join(sdk, "SDKSettings.json"))
	if err != nil || json.Unmarshal(data, &settings) != nil || settings.CanonicalName == "" {
		return "iphoneos"
	}
	return settings.CanonicalName
}

// usesVulkan is whether the program itself imports the vulkan package, as gui always does.
func usesVulkan(pkg string) bool {
	const gui = "github.com/AbsintheLab/gui"
	cmd := exec.Command("go", "list", "-deps", "-f", `{{.ImportPath}} {{join .Imports " "}}`, pkg)
	cmd.Env = append(os.Environ(), "GOOS=ios", "CGO_ENABLED=1")
	out, _ := cmd.Output()
	for line := range strings.Lines(string(out)) {
		names := strings.Fields(line)
		if names[0] != gui && !strings.HasPrefix(names[0], gui+"/") && slices.Contains(names[1:], gui+"/vulkan") {
			return true
		}
	}
	return false
}

// findMoltenVK looks next to the program for the framework that runs Vulkan on iOS.
func findMoltenVK(dir string) string {
	for _, path := range []string{"MoltenVK.xcframework/ios-arm64/MoltenVK.framework", "MoltenVK.framework"} {
		path = filepath.Join(dir, filepath.FromSlash(path))
		if _, err := os.Stat(filepath.Join(path, "MoltenVK")); err == nil {
			return path
		}
	}
	return ""
}

func infoPlist(c *config, exe, sdk string) map[string]any {
	portrait := []any{"UIInterfaceOrientationPortrait"}
	landscape := []any{"UIInterfaceOrientationLandscapeLeft", "UIInterfaceOrientationLandscapeRight"}
	turns := slices.Concat(portrait, landscape)
	pad := slices.Concat(turns, []any{"UIInterfaceOrientationPortraitUpsideDown"})
	switch c.Orientation {
	case "portrait":
		turns, pad = portrait, slices.Concat(portrait, []any{"UIInterfaceOrientationPortraitUpsideDown"})
	case "landscape":
		turns, pad = landscape, landscape
	}
	icon := func(files ...any) map[string]any {
		return map[string]any{"CFBundlePrimaryIcon": map[string]any{"CFBundleIconFiles": files}}
	}
	info := map[string]any{
		"CFBundleDevelopmentRegion":       "en",
		"CFBundleAllowMixedLocalizations": true, // the system's own words, such as Paste, in the user's language
		"CFBundleExecutable":              exe,
		"CFBundleIdentifier":              strings.ReplaceAll(c.ID, "_", "-"), // iOS takes no underscore
		"CFBundleInfoDictionaryVersion":   "6.0",
		"CFBundleName":                    c.Name,
		"CFBundleDisplayName":             c.Name,
		"CFBundlePackageType":             "APPL",
		"CFBundleShortVersionString":      c.Version,
		"CFBundleVersion":                 fmt.Sprint(c.Build),
		"CFBundleSupportedPlatforms":      []any{"iPhoneOS"},
		"CFBundleIcons":                   icon("AppIcon60x60"),
		"CFBundleIcons~ipad":              icon("AppIcon60x60", "AppIcon76x76", "AppIcon83.5x83.5"),
		"DTPlatformName":                  "iphoneos",
		"DTSDKName":                       sdk,
		"MinimumOSVersion":                minIOS,
		"LSRequiresIPhoneOS":              true,
		"UIDeviceFamily":                  []any{1, 2},
		"UIRequiredDeviceCapabilities":    []any{"arm64"},
		"UILaunchScreen":                  map[string]any{},
		// iOS refuses to open apps without it; the engine gives the scene its delegate.
		"UIApplicationSceneManifest":               map[string]any{"UIApplicationSupportsMultipleScenes": false},
		"UISupportedInterfaceOrientations":         turns,
		"UISupportedInterfaceOrientations~ipad":    pad,
		"UIApplicationSupportsIndirectInputEvents": true, // an iPad's mouse clicks as a pointer, not as a finger
		"CADisableMinimumFrameDurationOnPhone":     true, // 120 Hz
		"NSAppTransportSecurity":                   map[string]any{"NSAllowsLocalNetworking": true, "NSAllowsArbitraryLoads": c.HTTP},
	}
	maps.Copy(info, c.IOS)
	return info
}

// plist writes a property list. Its values are maps, lists, strings, bools and numbers, as JSON has
// them; a null leaves its key out.
func plist(dict map[string]any) []byte {
	var out bytes.Buffer
	out.WriteString(xml.Header + `<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">` +
		"\n<plist version=\"1.0\">\n")
	writePlist(&out, dict, "")
	out.WriteString("</plist>\n")
	return out.Bytes()
}

func writePlist(out *bytes.Buffer, value any, indent string) {
	text := func(tag, s string) {
		out.WriteString(indent + "<" + tag + ">")
		xml.EscapeText(out, []byte(s))
		out.WriteString("</" + tag + ">\n")
	}
	switch v := value.(type) {
	case map[string]any:
		out.WriteString(indent + "<dict>\n")
		for _, key := range slices.Sorted(maps.Keys(v)) {
			if v[key] != nil {
				writePlist(out, plistKey(key), indent+"\t")
				writePlist(out, v[key], indent+"\t")
			}
		}
		out.WriteString(indent + "</dict>\n")
	case []any:
		out.WriteString(indent + "<array>\n")
		for _, item := range v {
			writePlist(out, item, indent+"\t")
		}
		out.WriteString(indent + "</array>\n")
	case plistKey:
		text("key", string(v))
	case string:
		text("string", v)
	case bool:
		fmt.Fprintf(out, "%s<%t/>\n", indent, v)
	case int:
		text("integer", fmt.Sprint(v))
	case float64: // any number in JSON
		if v == float64(int64(v)) {
			text("integer", fmt.Sprint(int64(v)))
		} else {
			text("real", fmt.Sprint(v))
		}
	}
}

type plistKey string
