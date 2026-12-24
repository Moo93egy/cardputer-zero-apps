package ui

import (
	"encoding/binary"
	"image"
	"math"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"sync"
	"syscall"
	"unsafe"
)

const W, H = 320, 170

type framebuffer struct {
	mem             []byte
	w, h, bpp, line int
}

func ioctl(fd, req uintptr, p unsafe.Pointer) error {
	if _, _, e := syscall.Syscall(syscall.SYS_IOCTL, fd, req, uintptr(p)); e != 0 {
		return e
	}
	return nil
}

func openFB() (*framebuffer, error) {
	path := os.Getenv("ZERONOD_FB")
	if path == "" {
		path = "/dev/fb_lcd"
		if _, err := os.Stat(path); err != nil {
			path = "/dev/fb0"
		}
	}
	f, err := os.OpenFile(path, os.O_RDWR, 0)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	var vinfo [160]byte // struct fb_var_screeninfo
	var finfo [80]byte  // struct fb_fix_screeninfo on 64-bit
	if err := ioctl(f.Fd(), 0x4600, unsafe.Pointer(&vinfo)); err != nil {
		return nil, err
	}
	if err := ioctl(f.Fd(), 0x4602, unsafe.Pointer(&finfo)); err != nil {
		return nil, err
	}
	u := binary.LittleEndian
	fb := &framebuffer{w: int(u.Uint32(vinfo[0:])), h: int(u.Uint32(vinfo[4:])), bpp: int(u.Uint32(vinfo[24:])), line: int(u.Uint32(finfo[48:]))}
	fb.mem, err = syscall.Mmap(int(f.Fd()), 0, fb.line*fb.h, syscall.PROT_READ|syscall.PROT_WRITE, syscall.MAP_SHARED)
	return fb, err
}

func (fb *framebuffer) show(img *image.RGBA) {
	for y := 0; y < min(H, fb.h); y++ {
		src, dst := img.Pix[y*img.Stride:], fb.mem[y*fb.line:]
		for x := 0; x < min(W, fb.w); x++ {
			r, g, b := src[x*4], src[x*4+1], src[x*4+2]
			if fb.bpp == 16 {
				binary.LittleEndian.PutUint16(dst[x*2:], uint16(r>>3)<<11|uint16(g>>2)<<5|uint16(b>>3))
			} else {
				dst[x*4], dst[x*4+1], dst[x*4+2], dst[x*4+3] = b, g, r, 255
			}
		}
	}
}

// Key is one key press. Name is set for keys that type nothing.
type Key struct {
	Name   string
	Ch     rune
	Repeat bool
}

var named = map[uint16]string{1: "esc", 14: "back", 15: "tab", 28: "enter", 96: "enter", 102: "home", 103: "up", 104: "pgup",
	105: "left", 106: "right", 107: "end", 108: "down", 109: "pgdn", 111: "del"}

// The Cardputer Zero keyboard (a TCA8418 matrix) sends its own codes for the sym layer. Several of them
// are the codes of other keys on a normal keyboard: 26 is "!" there and "[" here.
var sym = map[uint16]rune{26: '!', 27: '@', 39: '#', 40: '$', 41: '%', 43: '^', 51: '&', 52: '*', 53: '(', 94: ')',
	55: '~', 69: '`', 70: '_', 71: '-', 72: '+', 73: '=', 74: '[', 75: ']', 76: '{', 77: '}',
	79: ';', 80: ':', 81: '\'', 82: '"', 83: '<', 85: '>', 86: '\\', 89: '|', 90: ',', 91: '.', 92: '/', 93: '?'}

var plain, shifted = map[uint16]rune{57: ' '}, map[uint16]rune{57: ' '}

func init() {
	for _, r := range []struct {
		first       uint16
		low, raised string
	}{{2, "1234567890-=", "!@#$%^&*()_+"}, {16, "qwertyuiop[]", "QWERTYUIOP{}"}, {30, "asdfghjkl;'`", "ASDFGHJKL:\"~"},
		{43, "\\zxcvbnm,./", "|ZXCVBNM<>?"}} {
		for i := range r.low {
			plain[r.first+uint16(i)], shifted[r.first+uint16(i)] = rune(r.low[i]), rune(r.raised[i])
		}
	}
}

// keyboard turns evdev codes into keys.
type keyboard struct {
	zero             bool // the Zero's own layout
	shift, alt, caps bool
}

func (k *keyboard) press(code uint16, value uint32) (Key, bool) {
	switch code {
	case 42, 54:
		k.shift = value != 0
		return Key{}, false
	case 29, 97, 56, 100:
		k.alt = value != 0
		return Key{}, false
	case 58:
		if value == 1 {
			k.caps = !k.caps
		}
		return Key{}, false
	}
	if value == 0 {
		return Key{}, false
	}
	rep := value == 2
	if code == 57 && (k.shift || k.alt) {
		return Key{Name: "lang", Repeat: rep}, true
	}
	if n := named[code]; n != "" {
		return Key{Name: n, Repeat: rep}, true
	}
	if c := sym[code]; k.zero && c != 0 {
		return Key{Ch: c, Repeat: rep}, true
	}
	c := plain[code]
	if letter := c >= 'a' && c <= 'z'; k.shift != (k.caps && letter) {
		c = shifted[code]
	}
	return Key{Ch: c, Repeat: rep}, c != 0
}

func readKeys(out chan<- Key) {
	paths, _ := filepath.Glob("/dev/input/event*")
	for _, p := range paths {
		b, _ := os.ReadFile("/sys/class/input/" + filepath.Base(p) + "/device/name")
		name := strings.ToLower(string(b))
		if strings.Contains(name, "mouse") {
			continue
		}
		f, err := os.Open(p)
		if err != nil {
			continue
		}
		go func() {
			defer f.Close()
			kb := keyboard{zero: strings.Contains(name, "tca8418")}
			b := make([]byte, 24)
			for {
				if n, err := f.Read(b); err != nil || n != 24 {
					return
				}
				if binary.LittleEndian.Uint16(b[16:]) != 1 {
					continue
				}
				if k, ok := kb.press(binary.LittleEndian.Uint16(b[18:]), binary.LittleEndian.Uint32(b[20:])); ok {
					out <- k
				}
			}
		}()
	}
}

var playing sync.Mutex

// Chime plays a short sound: two notes up when Claude is done, a double tap when it needs you.
func Chime(needs bool) {
	if !playing.TryLock() {
		return
	}
	go func() {
		defer playing.Unlock()
		notes := [][2]float64{{880, 0.11}, {1320, 0.18}}
		if needs {
			notes = [][2]float64{{1175, 0.08}, {0, 0.05}, {1175, 0.12}}
		}
		const rate = 22050
		var pcm []byte
		for _, n := range notes {
			count := int(rate * n[1])
			for i := range count {
				env := math.Min(1, float64(i)/200) * math.Pow(1-float64(i)/float64(count), 2)
				pcm = binary.LittleEndian.AppendUint16(pcm, uint16(int16(9000*env*math.Sin(2*math.Pi*n[0]*float64(i)/rate))))
			}
		}
		h := []byte("RIFF\x00\x00\x00\x00WAVEfmt \x10\x00\x00\x00\x01\x00\x01\x00")
		h = binary.LittleEndian.AppendUint32(h, rate)
		h = binary.LittleEndian.AppendUint32(h, rate*2)
		h = append(h, "\x02\x00\x10\x00data"...)
		h = binary.LittleEndian.AppendUint32(h, uint32(len(pcm)))
		binary.LittleEndian.PutUint32(h[4:], uint32(36+len(pcm)))
		f, err := os.CreateTemp("", "zeronod-*.wav")
		if err != nil {
			return
		}
		defer os.Remove(f.Name())
		f.Write(append(h, pcm...))
		f.Close()
		for _, c := range [][]string{{"pw-play"}, {"paplay"}, {"aplay", "-q"}} {
			if exec.Command(c[0], append(c[1:], f.Name())...).Run() == nil {
				return
			}
		}
	}()
}
