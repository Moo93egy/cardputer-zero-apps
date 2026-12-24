package ui

import (
	_ "embed"
	"image"
	"image/color"
	"image/draw"
	"strings"
	"unicode"

	"golang.org/x/image/font"
	"golang.org/x/image/font/opentype"
	"golang.org/x/image/math/fixed"
)

//go:embed fonts/DejaVuSansCondensed.ttf
var regularTTF []byte

//go:embed fonts/DejaVuSansCondensed-Bold.ttf
var boldTTF []byte

//go:embed fonts/DejaVuSansMono.ttf
var monoTTF []byte

type glyph struct {
	mask *image.Alpha
	at   image.Point
	adv  fixed.Int26_6
}

// typeface keeps drawn glyphs, because drawing them again for every frame is slow on the Zero.
type typeface struct {
	face   font.Face
	glyphs map[rune]*glyph
	height int
}

var (
	normal = newFace(regularTTF, 12, 15)
	small  = newFace(regularTTF, 10.5, 13)
	strong = newFace(boldTTF, 12, 15)
	big    = newFace(boldTTF, 20, 24)
	mono   = newFace(monoTTF, 10, 13)
)

func newFace(ttf []byte, size float64, height int) *typeface {
	f, err := opentype.Parse(ttf)
	if err != nil {
		panic(err)
	}
	fc, err := opentype.NewFace(f, &opentype.FaceOptions{Size: size, DPI: 72, Hinting: font.HintingFull})
	if err != nil {
		panic(err)
	}
	return &typeface{fc, map[rune]*glyph{}, height}
}

func (t *typeface) glyph(r rune) *glyph {
	if g := t.glyphs[r]; g != nil {
		return g
	}
	c := r
	if _, ok := t.face.GlyphAdvance(c); !ok {
		c = '□'
	}
	dr, mask, mp, adv, ok := t.face.Glyph(fixed.Point26_6{}, c)
	g := &glyph{adv: adv}
	if ok && !dr.Empty() {
		g.mask, g.at = image.NewAlpha(image.Rect(0, 0, dr.Dx(), dr.Dy())), dr.Min
		draw.Draw(g.mask, g.mask.Bounds(), mask, mp, draw.Src)
	}
	t.glyphs[r] = g
	return g
}

// width measures text as it is drawn, so Arabic is joined first.
func (t *typeface) width(s string) int {
	var w fixed.Int26_6
	for _, r := range shape([]rune(s)) {
		w += t.glyph(r).adv
	}
	return w.Ceil()
}

// put draws one line with its baseline at y and returns where it ends.
func put(img *image.RGBA, t *typeface, x, y int, c color.Color, s string) int {
	src, pen := image.NewUniform(c), fixed.I(x)
	for _, r := range visual(s) {
		g := t.glyph(r)
		if g.mask != nil {
			p := image.Pt(pen.Round(), y).Add(g.at)
			draw.DrawMask(img, g.mask.Bounds().Add(p), src, image.Point{}, g.mask, image.Point{}, draw.Over)
		}
		pen += g.adv
	}
	return pen.Ceil()
}

// fit shortens a line to a width.
func (t *typeface) fit(s string, w int) string {
	if t.width(s) <= w {
		return s
	}
	r := []rune(s)
	for len(r) > 0 && t.width(string(r)+"…") > w {
		r = r[:len(r)-1]
	}
	return string(r) + "…"
}

// wrap breaks text into lines at spaces, and inside words that are too long.
func (t *typeface) wrap(s string, w int) []string {
	var out []string
	s = strings.Map(func(r rune) rune {
		if r != '\n' && unicode.IsControl(r) && r != '\t' {
			return -1
		}
		return r
	}, strings.ReplaceAll(s, "\t", "    "))
	for _, para := range strings.Split(s, "\n") {
		r := []rune(para)
		for {
			n, space := 0, -1
			var used fixed.Int26_6
			for n < len(r) {
				// Joined Arabic is never wider than its separate letters, so this fits.
				used += t.glyph(r[n]).adv
				if used.Ceil() > w && n > 0 {
					break
				}
				if r[n] == ' ' {
					space = n
				}
				n++
			}
			if n == len(r) {
				out = append(out, string(r))
				break
			}
			cut, next := n, n
			if r[n] == ' ' {
				next = n + 1
			} else if space > 0 {
				cut, next = space, space+1
			}
			out = append(out, string(r[:cut]))
			r = r[next:]
		}
	}
	return out
}

func fill(img *image.RGBA, r image.Rectangle, c color.Color) {
	draw.Draw(img, r, image.NewUniform(c), image.Point{}, draw.Src)
}

// box draws a rounded rectangle.
func box(img *image.RGBA, r image.Rectangle, rad int, c color.Color) {
	for y := r.Min.Y; y < r.Max.Y; y++ {
		for x := r.Min.X; x < r.Max.X; x++ {
			dx := max(r.Min.X+rad-x, x-(r.Max.X-1-rad), 0)
			dy := max(r.Min.Y+rad-y, y-(r.Max.Y-1-rad), 0)
			if dx*dx+dy*dy <= rad*rad+rad/2 {
				img.Set(x, y, c)
			}
		}
	}
}
