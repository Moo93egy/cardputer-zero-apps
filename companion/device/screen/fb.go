// Package screen is the ZeroLink app on the Cardputer Zero's own 320x170 display.
package screen

import (
	"encoding/binary"
	"image"
	"os"
	"path/filepath"
	"strings"
	"syscall"
	"unsafe"
)

const W, H = 320, 170

type framebuffer struct {
	mem             []byte
	w, h, bpp, line int
}

func ioctl(fd uintptr, req uintptr, p unsafe.Pointer) error {
	if _, _, e := syscall.Syscall(syscall.SYS_IOCTL, fd, req, uintptr(p)); e != 0 {
		return e
	}
	return nil
}

func openFB() (*framebuffer, error) {
	path := os.Getenv("ZEROLINK_FB")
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

type key int

const (
	kEsc key = iota + 1
	kEnter
	kUp
	kDown
	kLeft
	kRight
	kDel
	kEscUp
)

// The F X Z C keys carry the arrows on the Cardputer Zero.
var keymap = map[uint16]key{1: kEsc, 28: kEnter, 96: kEnter, 57: kEnter, 103: kUp, 33: kUp, 108: kDown, 45: kDown,
	105: kLeft, 44: kLeft, 106: kRight, 46: kRight, 15: kRight, 14: kDel, 111: kDel}

func keys(out chan<- key) {
	paths, _ := filepath.Glob("/dev/input/event*")
	for _, p := range paths {
		name, _ := os.ReadFile("/sys/class/input/" + filepath.Base(p) + "/device/name")
		if strings.Contains(strings.ToLower(string(name)), "mouse") {
			continue
		}
		f, err := os.Open(p)
		if err != nil {
			continue
		}
		go func() {
			defer f.Close()
			b := make([]byte, 24)
			for {
				if n, err := f.Read(b); err != nil || n != 24 {
					return
				}
				typ, code, val := binary.LittleEndian.Uint16(b[16:]), binary.LittleEndian.Uint16(b[18:]), binary.LittleEndian.Uint32(b[20:])
				if k, ok := keymap[code]; ok && typ == 1 && val == 1 {
					out <- k
				} else if ok && typ == 1 && val == 0 && k == kEsc {
					out <- kEscUp
				}
			}
		}()
	}
}
