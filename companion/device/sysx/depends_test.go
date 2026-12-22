package sysx

import "testing"

func TestMet(t *testing.T) {
	have := map[string]string{"libc6": "2.41-12", "mpv": "0.40", "python3": "3.13.5-1"}
	for field, want := range map[string]bool{
		"":                                  true,
		"libc6":                             true,
		"libc6 (>= 2.38), mpv":              true,
		"libc6 (>= 2.42)":                   false,
		"libc6 (>= 2.38), ffmpeg":           false,
		"vlc | mpv":                         true,
		"vlc | ffmpeg":                      false,
		"python3:any (>= 3.11), mpv (<< 1)": true,
		"${broken}":                         false,
		"?":                                 false,
	} {
		if met(field, have) != want {
			t.Errorf("%q: want %v", field, want)
		}
	}
}
