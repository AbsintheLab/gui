// Command gui packages a program that uses github.com/AbsintheLab/gui as an app for the systems
// that need more than an executable.
//
//	go run github.com/AbsintheLab/gui/cmd/gui build -target android
//	go run github.com/AbsintheLab/gui/cmd/gui run -target android
//	go run github.com/AbsintheLab/gui/cmd/gui build -target ios
//
// Run it in the folder of the program's main package. An optional gui.json there describes the app
// (see docs/android.md and docs/ios.md).
package main

import (
	"errors"
	"flag"
	"fmt"
	"os"
	"os/exec"
	"strings"
)

const usage = `Usage:

  gui build -target android [flags] [package]   build the APK
  gui run   -target android [flags] [package]   build it, install it on the connected device, open it
                                                and show what it prints
  gui build -target ios [-o app] [package]      build the .app, for xtool or Xcode to sign and install
  gui key   <file>                              create a signing key for Android releases

Flags of build and run:

  -target  android or ios
  -o       where to write the app (default: <name>.apk or <name>.app)

Android's:

  -arch    comma separated: arm64, amd64, arm, 386 (default: arm64; run asks the device)
  -key     signing key made by "gui key" (default: a debug key of this computer)
  -device  the device "adb devices" lists, when there is more than one
`

type options struct {
	target string
	out    string
	arch   string
	key    string
	device string
	pkg    string

	terminal int // see config
}

func main() {
	if err := command(os.Args[1:]); err != nil {
		var failed *exec.ExitError
		if !errors.As(err, &failed) || !strings.HasPrefix(err.Error(), "exit status") {
			fmt.Fprintln(os.Stderr, "gui:", err)
		}
		os.Exit(1)
	}
}

func command(args []string) error {
	if len(args) == 0 {
		fmt.Fprint(os.Stderr, usage)
		os.Exit(2)
	}
	switch args[0] {
	case "key":
		if len(args) != 2 {
			return errors.New("gui key: say where to write the key, as in: gui key release.pem")
		}
		return newKey(args[1])
	case "build", "run":
		var o options
		f := flag.NewFlagSet("gui "+args[0], flag.ExitOnError)
		f.Usage = func() { fmt.Fprint(os.Stderr, usage) }
		f.StringVar(&o.target, "target", "", "")
		f.StringVar(&o.out, "o", "", "")
		f.StringVar(&o.arch, "arch", "", "")
		f.StringVar(&o.key, "key", "", "")
		f.StringVar(&o.device, "device", "", "")
		f.Parse(args[1:])
		if f.NArg() > 1 {
			return errors.New("only one package can be built at a time")
		}
		o.pkg = "."
		if f.NArg() == 1 {
			o.pkg = f.Arg(0)
		}
		switch {
		case o.target == "android" && args[0] == "run":
			return runAndroid(o)
		case o.target == "android":
			_, err := buildAndroid(o)
			return err
		case o.target == "ios" && args[0] == "run":
			return errors.New("-target ios: use gui build, then install the app with: xtool install <name>.app")
		case o.target == "ios":
			return buildIOS(o)
		}
		return fmt.Errorf("-target %q: use android or ios; for a desktop, use go build", o.target)
	}
	fmt.Fprint(os.Stderr, usage)
	os.Exit(2)
	return nil
}
