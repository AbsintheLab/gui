//go:build ios

package gui

/*
#include <stdbool.h>

typedef struct {
	const char *files, *zone;
	bool terminal;
} IOSStart;
extern IOSStart engine_ios_start(void);
*/
import "C"
import (
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"runtime/debug"
	"time"
	_ "time/tzdata" // Go does not read the system's on iOS
)

// The program finds what it would on a computer: a folder of its own to run in, with the files packed
// with it, and the local time. This runs before the init of anything that imports gui.
//
// UIKit only runs on the process's first thread, so main stays on it for Start.
func init() {
	runtime.LockOSThread()
	p := C.engine_ios_start()
	if !p.terminal {
		toLog()
		if dir, err := os.UserCacheDir(); err == nil {
			keepCrash(filepath.Join(dir, "gui-crash.txt"))
		}
	}
	if zone, err := time.LoadLocation(C.GoString(p.zone)); err == nil {
		time.Local = zone
	}
	os.Chdir(C.GoString(p.files))
}

// keepCrash has a panic written to path, since nothing can log it as the program dies, and logs the
// one the last run left there.
func keepCrash(path string) {
	if last, err := os.ReadFile(path); err == nil && len(last) > 0 {
		fmt.Fprintf(os.Stderr, "gui: the last run crashed:\n%s", last)
	}
	if f, err := os.Create(path); err == nil {
		debug.SetCrashOutput(f, debug.CrashOptions{})
		f.Close()
	}
}
