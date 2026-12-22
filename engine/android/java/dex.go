// Package java holds the compiled Java side of the Android engine, for cmd/gui to package.
package java

import _ "embed"

// Dex is what build.sh makes of com/absinthelab/gui.
//
//go:embed classes.dex
var Dex []byte
