//go:build android || ios

package gui

/*
#include <stdlib.h>

extern void engine_log(const char *line);
*/
import "C"
import (
	"bufio"
	"log"
	"os"
	"strings"
	"unsafe"
)

// Kept open: files opened later would get their numbers, and the system's libraries write to those.
var console = [2]os.File{*os.Stdout, *os.Stderr}

var printed chan struct{} // closed once everything printed is in the log

// toLog sends what the program prints to the system's log, since phones throw it away.
func toLog() {
	log.SetOutput(systemLog{})
	r, w, err := os.Pipe()
	if err != nil {
		return
	}
	*os.Stdout, *os.Stderr = *w, *w
	printed = make(chan struct{})
	go func() {
		defer close(printed)
		lines := bufio.NewReader(r)
		for {
			line, err := lines.ReadString('\n')
			if line != "" {
				systemLog{}.Write([]byte(line))
			}
			if err != nil {
				return
			}
		}
	}()
}

// systemLog gets the lines of package log at once, so log.Fatal's is not lost as the program ends.
type systemLog struct{}

func (systemLog) Write(b []byte) (int, error) {
	for line := range strings.SplitSeq(strings.TrimSuffix(string(b), "\n"), "\n") {
		c := C.CString(line)
		C.engine_log(c)
		C.free(unsafe.Pointer(c))
	}
	return len(b), nil
}
