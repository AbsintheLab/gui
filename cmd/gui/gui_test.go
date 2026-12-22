package main

import (
	"archive/zip"
	"bytes"
	"crypto/ecdsa"
	"crypto/sha256"
	"crypto/x509"
	"encoding/binary"
	"image/png"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestDefaultID(t *testing.T) {
	for path, want := range map[string]string{
		"github.com/ana/app":     "com.github.ana.app",
		"github.com/Ana/my-game": "com.github.ana.my_game",
		"demo":                   "com.example.demo",
		"demo/2048":              "com.example.demo.a2048",
	} {
		if got := defaultID(path); got != want || !idPattern.MatchString(got) {
			t.Errorf("defaultID(%q) = %q, want %q", path, got, want)
		}
	}
}

func TestExitReason(t *testing.T) {
	for info, want := range map[string]string{
		"reason=1 (EXIT_SELF) subreason=0 (UNKNOWN) status=0":          "",
		"reason=1 (EXIT_SELF) subreason=0 (UNKNOWN) status=2":          ": EXIT_SELF, status 2",
		"reason=5 (APP CRASH(NATIVE)) subreason=0 (UNKNOWN) status=11": ": APP CRASH(NATIVE), status 11",
		"nothing yet": "",
	} {
		if got := exitReason(info); got != want {
			t.Errorf("exitReason(%q) = %q, want %q", info, got, want)
		}
	}
}

// chunk takes a value with its length before it off the front of b.
func chunk(t *testing.T, b *[]byte) []byte {
	t.Helper()
	if len(*b) < 4 || int(binary.LittleEndian.Uint32(*b)) > len(*b)-4 {
		t.Fatal("the signature ends too soon")
	}
	n := 4 + int(binary.LittleEndian.Uint32(*b))
	out := (*b)[4:n]
	*b = (*b)[n:]
	return out
}

func TestAPK(t *testing.T) {
	path := filepath.Join(t.TempDir(), "key.pem")
	if err := newKey(path); err != nil {
		t.Fatal(err)
	}
	if err := newKey(path); err == nil {
		t.Error("a new key was written over another one")
	}
	key, err := loadKey(path)
	if err != nil {
		t.Fatal(err)
	}
	pack := newAPK()
	files := map[string][]byte{
		"AndroidManifest.xml":              bytes.Repeat([]byte("manifest"), 100),
		"lib/arm64-v8a/libapp.so":          bytes.Repeat([]byte{1, 2, 3}, 1<<20),
		"assets/pasta/açaí \U0001F347.txt": []byte("x"),
	}
	for _, name := range []string{"AndroidManifest.xml", "assets/pasta/açaí \U0001F347.txt"} {
		if err := pack.compress(name, files[name]); err != nil {
			t.Fatal(err)
		}
	}
	if err := pack.store("lib/arm64-v8a/libapp.so", files["lib/arm64-v8a/libapp.so"], 16<<10); err != nil {
		t.Fatal(err)
	}
	out, err := pack.sign(key)
	if err != nil {
		t.Fatal(err)
	}

	r, err := zip.NewReader(bytes.NewReader(out), int64(len(out)))
	if err != nil {
		t.Fatal(err)
	}
	for _, f := range r.File {
		in, err := f.Open()
		if err != nil {
			t.Fatal(err)
		}
		got, err := io.ReadAll(in)
		if err != nil || !bytes.Equal(got, files[f.Name]) {
			t.Errorf("%s came out different (%v)", f.Name, err)
		}
		if at, _ := f.DataOffset(); strings.HasPrefix(f.Name, "lib/") && (at%(16<<10) != 0 || f.Method != zip.Store) {
			t.Errorf("%s starts at %d, which the system cannot map", f.Name, at)
		}
		delete(files, f.Name)
	}
	if len(files) > 0 {
		t.Errorf("the APK is missing %d files", len(files))
	}

	// The signature is right before the zip's directory, and covers everything but itself.
	end := bytes.Clone(out[len(out)-22:])
	dirAt := int(binary.LittleEndian.Uint32(end[16:]))
	if string(out[dirAt-16:dirAt]) != "APK Sig Block 42" {
		t.Fatal("the APK is not signed")
	}
	size := int(binary.LittleEndian.Uint64(out[dirAt-24:]))
	start := dirAt - size - 8
	block := out[start+8+8+4 : dirAt-24]
	signers := chunk(t, &block)
	one := chunk(t, &signers)
	signed, signatures, public := chunk(t, &one), chunk(t, &one), chunk(t, &one)
	signature := chunk(t, &signatures)[4:]
	pub, err := x509.ParsePKIXPublicKey(public)
	if err != nil {
		t.Fatal(err)
	}
	hash := sha256.Sum256(signed)
	if !ecdsa.VerifyASN1(pub.(*ecdsa.PublicKey), hash[:], chunk(t, &signature)) {
		t.Error("the signature is wrong")
	}
	digests := chunk(t, &signed)
	of := chunk(t, &digests)[4:]
	binary.LittleEndian.PutUint32(end[16:], uint32(start))
	if !bytes.Equal(chunk(t, &of), digest(out[:start], out[dirAt:len(out)-22], end)) {
		t.Error("the signature is of something else")
	}
}

func TestPlist(t *testing.T) {
	c := &config{ID: "com.example.my_app", Name: "Café & <Cia>", Version: "1.2", Build: 7, Orientation: "portrait",
		IOS: map[string]any{"NSCameraUsageDescription": "To scan", "UILaunchScreen": nil, "Rate": 1.5, "Count": 3.0}}
	got := strings.Join(strings.Fields(string(plist(infoPlist(c, "Caf", "iphoneos18.0")))), "")
	for _, want := range []string{
		"<key>CFBundleIdentifier</key><string>com.example.my-app</string>",
		"<key>CFBundleName</key><string>Café&amp;&lt;Cia&gt;</string>",
		"<key>CFBundleVersion</key><string>7</string>",
		"<key>NSCameraUsageDescription</key><string>Toscan</string>",
		"<key>Rate</key><real>1.5</real>",
		"<key>Count</key><integer>3</integer>",
		"<key>UIApplicationSceneManifest</key><dict><key>UIApplicationSupportsMultipleScenes</key><false/></dict>",
		"<key>UISupportedInterfaceOrientations</key><array><string>UIInterfaceOrientationPortrait</string></array>",
	} {
		if !strings.Contains(got, want) {
			t.Errorf("Info.plist lacks %s", want)
		}
	}
	if strings.Contains(got, "UILaunchScreen") {
		t.Error("a null in gui.json did not take the key out")
	}
}

func TestExecutableName(t *testing.T) {
	for name, want := range map[string]string{"Meu App": "MeuApp", "2048": "2048", "日本": "app", "Files": "app"} {
		if got := executableName(name); got != want {
			t.Errorf("executableName(%q) = %q, want %q", name, got, want)
		}
	}
}

func TestCheckApp(t *testing.T) {
	dir := t.TempDir()
	app := filepath.Join(dir, "My.app")
	if err := checkApp(app); err != nil {
		t.Error(err)
	}
	if checkApp(dir) == nil {
		t.Error("a folder that is no .app would be replaced")
	}
	os.Mkdir(app, 0o755)
	os.WriteFile(filepath.Join(app, "notes.txt"), nil, 0o644)
	if checkApp(app) == nil {
		t.Error("a folder that only has an app's name would be replaced")
	}
	os.WriteFile(filepath.Join(app, "Info.plist"), nil, 0o644)
	if err := checkApp(app); err != nil {
		t.Error(err)
	}
}

func TestIcons(t *testing.T) {
	icon, err := openIcon("")
	if err != nil {
		t.Fatal(err)
	}
	img, err := png.Decode(bytes.NewReader(squareIcon(icon, 167)))
	if err != nil {
		t.Fatal(err)
	}
	if b := img.Bounds(); b.Dx() != 167 || b.Dy() != 167 {
		t.Errorf("the icon is %v", b)
	}
	if o, ok := img.(interface{ Opaque() bool }); !ok || !o.Opaque() {
		t.Error("iOS shows black where an icon is transparent")
	}
}

func TestEachFile(t *testing.T) {
	dir := t.TempDir()
	os.MkdirAll(filepath.Join(dir, "sons", "a"), 0o755)
	os.WriteFile(filepath.Join(dir, "sons", "a", "tom.wav"), nil, 0o644)
	c := &config{dir: dir, Files: []string{"sons", "sons/a/tom.wav"}}
	var got []string
	if err := c.eachFile(func(_, name string) error { got = append(got, name); return nil }); err != nil {
		t.Fatal(err)
	}
	if len(got) != 1 || got[0] != "sons/a/tom.wav" {
		t.Errorf("the files are %q", got)
	}
	c.Files = []string{"../outside"}
	if c.eachFile(func(_, _ string) error { return nil }) == nil {
		t.Error("a file outside the program's folder was taken")
	}
	c.Files = []string{"missing"}
	if c.eachFile(func(_, _ string) error { return nil }) == nil {
		t.Error("a missing file was ignored")
	}
}
