// Package sound holds the sounds behind the public gui/audio package.
// It reaches the engine only through the hooks the gui package sets.
package sound

import (
	"errors"
	"fmt"
	"math"
	"sync"
	"sync/atomic"
)

// Operations OnCommand sends to the engine. The values match types/audio.h.
const (
	OpPlay int32 = iota
	OpResume
	OpPause
	OpStop
	OpLoop
	OpVolume
	OpClose
)

// The engine is reached through these, which the gui package sets. OnLoad reads the file as the
// sound with this id and OnCommand acts on a loaded sound (id 0 is the volume of everything).
var (
	OnLoad    func(id uint64, path string, stream bool) error
	OnCommand func(id uint64, op int32, value float32)
	OnPlaying func(id uint64) bool
)

var errNoEngine = errors.New("audio: engine not loaded (import github.com/AbsintheLab/gui)")

var soundIDs atomic.Uint64

// startMu keeps Load and SetVolume from starting the engine at the same time.
var startMu sync.Mutex

// SetVolume sets the volume of everything that plays, in percent: 100 is normal, 0 is silent.
func SetVolume(percent float32) error {
	if err := checkVolume(percent); err != nil {
		return err
	}
	if OnCommand == nil {
		return errNoEngine
	}
	startMu.Lock()
	defer startMu.Unlock()
	OnCommand(0, OpVolume, percent/100)
	return nil
}

func checkVolume(percent float32) error {
	if !(percent >= 0 && percent <= math.MaxFloat32) {
		return fmt.Errorf("audio: SetVolume(%v): use um número finito >= 0", percent)
	}
	return nil
}

func clampVolume(percent float32) float32 {
	if percent != percent {
		return 0
	}
	return min(max(percent, 0), 1000) / 100
}

// Sound is a loaded file. Keep it and Close it when done.
// Its methods can be called from any goroutine, and do nothing after Close.
type Sound struct {
	id uint64
}

// Load reads a file into memory, so it starts at once.
func Load(path string) (*Sound, error) {
	return load(path, false)
}

// Stream reads a file while it plays instead of all at once.
func Stream(path string) (*Sound, error) {
	return load(path, true)
}

func load(path string, stream bool) (*Sound, error) {
	if OnLoad == nil {
		return nil, errNoEngine
	}
	id := soundIDs.Add(1)
	startMu.Lock()
	err := OnLoad(id, path, stream)
	startMu.Unlock()
	if err != nil {
		return nil, errors.New("audio: " + path + ": " + err.Error())
	}
	return &Sound{id: id}, nil
}

func (s *Sound) command(op int32, value float32) *Sound {
	if s != nil && OnCommand != nil {
		OnCommand(s.id, op, value)
	}
	return s
}

// Play starts the sound from the beginning, even if it is already playing.
func (s *Sound) Play() *Sound {
	return s.command(OpPlay, 0)
}

// Resume continues a paused sound from where it stopped.
func (s *Sound) Resume() *Sound {
	return s.command(OpResume, 0)
}

func (s *Sound) Pause() *Sound {
	return s.command(OpPause, 0)
}

// Stop stops the sound and rewinds it.
func (s *Sound) Stop() *Sound {
	return s.command(OpStop, 0)
}

// SetLoop makes the sound start over every time it ends.
func (s *Sound) SetLoop(loop bool) *Sound {
	if loop {
		return s.command(OpLoop, 1)
	}
	return s.command(OpLoop, 0)
}

// SetVolume sets this sound's volume in percent: 100 is normal, 0 is silent.
// NaN, infinities and negative values panic.
func (s *Sound) SetVolume(percent float32) *Sound {
	if err := checkVolume(percent); err != nil {
		panic(err.Error())
	}
	return s.command(OpVolume, percent/100)
}

// Playing reports whether the sound is playing right now.
func (s *Sound) Playing() bool {
	return s != nil && OnPlaying != nil && OnPlaying(s.id)
}

// Close stops the sound and frees it.
func (s *Sound) Close() {
	s.command(OpClose, 0)
}
