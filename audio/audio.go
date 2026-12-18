// Package audio plays sound files. It needs no window, but the engine lives in the gui
// package, so the program must import it (as `import _ "github.com/AbsintheLab/gui"` if it
// uses nothing else from it).
package audio

import "github.com/AbsintheLab/gui/internal/sound"

// Sound is a loaded file. Keep it and Close it when done.
type Sound = sound.Sound

// Load reads a .wav, .mp3 or .flac file into memory, so it starts at once. Use it for effects.
func Load(path string) (*Sound, error) {
	return sound.Load(path)
}

// Stream reads a file while it plays instead of all at once. Use it for long music.
func Stream(path string) (*Sound, error) {
	return sound.Stream(path)
}

// SetVolume sets the volume of everything that plays, in percent: 100 is normal, 0 is silent.
// NaN, infinities and negative values return an error.
func SetVolume(percent float32) error {
	return sound.SetVolume(percent)
}
