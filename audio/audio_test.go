package audio_test

import (
	"encoding/binary"
	_ "github.com/AbsintheLab/gui"
	"github.com/AbsintheLab/gui/audio"
	"math"
	"os"
	"path/filepath"
	"testing"
	"time"
)

// silentWav writes a mono 16-bit 8 kHz file of silence, so the tests make no noise.
func silentWav(t *testing.T, ms int) string {
	t.Helper()
	samples := 8000 * ms / 1000
	data := make([]byte, 44+samples*2)
	copy(data[0:], "RIFF")
	binary.LittleEndian.PutUint32(data[4:], uint32(36+samples*2))
	copy(data[8:], "WAVEfmt ")
	binary.LittleEndian.PutUint32(data[16:], 16)
	binary.LittleEndian.PutUint16(data[20:], 1)
	binary.LittleEndian.PutUint16(data[22:], 1)
	binary.LittleEndian.PutUint32(data[24:], 8000)
	binary.LittleEndian.PutUint32(data[28:], 16000)
	binary.LittleEndian.PutUint16(data[32:], 2)
	binary.LittleEndian.PutUint16(data[34:], 16)
	copy(data[36:], "data")
	binary.LittleEndian.PutUint32(data[40:], uint32(samples*2))
	path := filepath.Join(t.TempDir(), "silêncio.wav")
	if err := os.WriteFile(path, data, 0o600); err != nil {
		t.Fatal(err)
	}
	return path
}

func waitFor(cond func() bool) bool {
	for range 100 {
		if cond() {
			return true
		}
		time.Sleep(20 * time.Millisecond)
	}
	return false
}

func TestMissingFile(t *testing.T) {
	if err := needDevice(t); err != nil {
		t.Skip(err)
	}
	if _, err := audio.Load(filepath.Join(t.TempDir(), "nao-existe.wav")); err == nil {
		t.Fatal("Load of a missing file returned no error")
	}
}

func TestPlayToEnd(t *testing.T) {
	if err := needDevice(t); err != nil {
		t.Skip(err)
	}
	s, err := audio.Load(silentWav(t, 150))
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	s.SetVolume(0)
	if s.Playing() {
		t.Fatal("playing before Play")
	}
	s.Play()
	if !s.Playing() {
		t.Fatal("not playing after Play")
	}
	if !waitFor(func() bool { return !s.Playing() }) {
		t.Fatal("never ended")
	}
	s.Play()
	if !s.Playing() {
		t.Fatal("Play did not start it again after the end")
	}
}

func TestLoopPauseStop(t *testing.T) {
	if err := needDevice(t); err != nil {
		t.Skip(err)
	}
	s, err := audio.Stream(silentWav(t, 100))
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	s.SetVolume(0).SetLoop(true).Play()
	time.Sleep(400 * time.Millisecond)
	if !s.Playing() {
		t.Fatal("a looping sound ended")
	}
	s.Pause()
	if s.Playing() {
		t.Fatal("playing after Pause")
	}
	s.Resume()
	if !s.Playing() {
		t.Fatal("not playing after Resume")
	}
	s.Stop()
	if s.Playing() {
		t.Fatal("playing after Stop")
	}
}

func TestCloseTwice(t *testing.T) {
	if err := needDevice(t); err != nil {
		t.Skip(err)
	}
	s, err := audio.Load(silentWav(t, 50))
	if err != nil {
		t.Fatal(err)
	}
	s.Close()
	s.Close()
	s.Play()
	if s.Playing() {
		t.Fatal("a closed sound plays")
	}
}

func TestMasterVolume(t *testing.T) {
	if err := audio.SetVolume(50); err != nil {
		t.Skip(err)
	}
	if err := audio.SetVolume(0); err != nil {
		t.Fatal(err)
	}
	if err := audio.SetVolume(100); err != nil {
		t.Fatal(err)
	}
}

func needDevice(t *testing.T) error {
	t.Helper()
	s, err := audio.Load(silentWav(t, 20))
	if err != nil {
		return err
	}
	s.Close()
	return nil
}

func TestInvalidVolume(t *testing.T) {
	for _, v := range []float32{-1, float32(math.NaN()), float32(math.Inf(1))} {
		if err := audio.SetVolume(v); err == nil {
			t.Errorf("SetVolume(%v) aceitou", v)
		}
		func() {
			defer func() {
				if recover() == nil {
					t.Errorf("Sound.SetVolume(%v) não deu panic", v)
				}
			}()
			(&audio.Sound{}).SetVolume(v)
		}()
	}
}
