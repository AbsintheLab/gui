//go:build android

package gui

/*
typedef struct {
	const char *apk, *files, *cache, *zone;
	int terminal;
} AndroidStart;
extern AndroidStart engine_android_start(void);
extern void engine_android_end(void);
*/
import "C"
import (
	"archive/zip"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"runtime/debug"
	"strings"
	"syscall"
	"time"
)

// Android loads the program as a library, which does not run main by itself.
//
//go:linkname mainMain main.main
func mainMain()

//export guiMain
func guiMain() {
	run := mainMain // the linker only knows its address later
	run()
	os.Stdout.Close()
	if printed != nil {
		<-printed
	}
	C.engine_android_end()
	time.Sleep(time.Second)
	os.Exit(0) // the program holds the UI thread, so that did not work
}

// The program finds what it would on a computer: a folder of its own to run in, with the files packed
// with it, and the usual places for its data and temporary files. This runs before the init of
// anything that imports gui.
func init() {
	debug.SetTraceback("single") // Go's default, off in the mode some versions of Android start apps in
	p := C.engine_android_start()
	files, cache := C.GoString(p.files), C.GoString(p.cache)
	os.Setenv("HOME", files)
	os.Setenv("TMPDIR", cache)
	os.Setenv("XDG_CACHE_HOME", cache)
	if !toTerminal(int(p.terminal)) {
		toLog() // adb logcat -s gui
	}
	if zone, err := time.LoadLocation(C.GoString(p.zone)); err == nil {
		time.Local = zone
	}
	if err := unpack(C.GoString(p.apk), files); err != nil {
		fmt.Fprintln(os.Stderr, "gui: the app's files:", err)
	}
	os.Chdir(files)
}

// toTerminal sends what the program prints to the terminal "gui run" was called in, which listens on
// the computer's side of port. It returns false for an app opened by itself.
func toTerminal(port int) bool {
	if port == 0 {
		return false
	}
	fd, err := syscall.Socket(syscall.AF_INET, syscall.SOCK_STREAM|syscall.SOCK_CLOEXEC, 0)
	if err != nil {
		return false
	}
	if err := syscall.Connect(fd, &syscall.SockaddrInet4{Port: port, Addr: [4]byte{127, 0, 0, 1}}); err != nil {
		syscall.Close(fd)
		return false
	}
	f := os.NewFile(uintptr(fd), "terminal")
	debug.SetCrashOutput(f, debug.CrashOptions{})
	*os.Stdout, *os.Stderr = *f, *f
	return true
}

// unpack copies the files packed with the app to dir, once for every version of it.
func unpack(apk, dir string) error {
	info, err := os.Stat(apk)
	if err != nil {
		return err
	}
	version := fmt.Sprint(info.Size(), info.ModTime().UnixNano())
	mark := filepath.Join(dir, ".gui-files")
	if done, err := os.ReadFile(mark); err == nil && string(done) == version {
		return nil
	}
	r, err := zip.OpenReader(apk)
	if err != nil {
		return err
	}
	defer r.Close()
	for _, f := range r.File {
		name, ok := strings.CutPrefix(f.Name, "assets/")
		if !ok || !filepath.IsLocal(name) || strings.HasSuffix(name, "/") {
			continue
		}
		if err := unpackFile(f, filepath.Join(dir, name)); err != nil {
			return err
		}
	}
	return os.WriteFile(mark, []byte(version), 0o600)
}

func unpackFile(f *zip.File, path string) error {
	if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
		return err
	}
	in, err := f.Open()
	if err != nil {
		return err
	}
	defer in.Close()
	out, err := os.Create(path)
	if err != nil {
		return err
	}
	if _, err := io.Copy(out, in); err != nil {
		out.Close()
		return err
	}
	return out.Close()
}
