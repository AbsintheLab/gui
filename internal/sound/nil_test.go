package sound

import "testing"

func TestNilSound(t *testing.T) {
	var s *Sound
	s.Play().SetVolume(50).Close()
	if s.Playing() {
		t.Fatal("nil sound playing")
	}
}
