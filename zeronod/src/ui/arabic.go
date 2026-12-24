package ui

import "unicode"

// forms holds, for each Arabic letter, its isolated form in Unicode's presentation forms block and how
// many forms it has: 4 (joins on both sides), 2 (joins only to the letter before it) or 1.
var forms = map[rune]struct {
	first rune
	n     int
}{
	'ء': {0xFE80, 1}, 'آ': {0xFE81, 2}, 'أ': {0xFE83, 2}, 'ؤ': {0xFE85, 2}, 'إ': {0xFE87, 2}, 'ئ': {0xFE89, 4}, 'ا': {0xFE8D, 2},
	'ب': {0xFE8F, 4}, 'ة': {0xFE93, 2}, 'ت': {0xFE95, 4}, 'ث': {0xFE99, 4}, 'ج': {0xFE9D, 4}, 'ح': {0xFEA1, 4}, 'خ': {0xFEA5, 4},
	'د': {0xFEA9, 2}, 'ذ': {0xFEAB, 2}, 'ر': {0xFEAD, 2}, 'ز': {0xFEAF, 2}, 'س': {0xFEB1, 4}, 'ش': {0xFEB5, 4}, 'ص': {0xFEB9, 4},
	'ض': {0xFEBD, 4}, 'ط': {0xFEC1, 4}, 'ظ': {0xFEC5, 4}, 'ع': {0xFEC9, 4}, 'غ': {0xFECD, 4}, 'ف': {0xFED1, 4}, 'ق': {0xFED5, 4},
	'ك': {0xFED9, 4}, 'ل': {0xFEDD, 4}, 'م': {0xFEE1, 4}, 'ن': {0xFEE5, 4}, 'ه': {0xFEE9, 4}, 'و': {0xFEED, 2}, 'ى': {0xFEEF, 2},
	'ي': {0xFEF1, 4},
}

var lamAlef = map[rune]rune{'آ': 0xFEF5, 'أ': 0xFEF7, 'إ': 0xFEF9, 'ا': 0xFEFB}

const tatweel = 'ـ'

func mark(r rune) bool { return unicode.Is(unicode.Mn, r) }

func joinsNext(r rune) bool { return r == tatweel || forms[r].n == 4 }
func joinsPrev(r rune) bool { return r == tatweel || forms[r].n >= 2 }

// shape picks the joined form of every Arabic letter. The order stays as typed.
func shape(in []rune) []rune {
	plain := true
	for _, r := range in {
		if r >= 0x600 && r < 0x700 {
			plain = false
			break
		}
	}
	if plain {
		return in
	}
	next := func(i int) (rune, int) {
		for i++; i < len(in); i++ {
			if !mark(in[i]) {
				return in[i], i
			}
		}
		return 0, i
	}
	out := make([]rune, 0, len(in))
	var prev rune
	for i := 0; i < len(in); i++ {
		r := in[i]
		if mark(r) {
			out = append(out, r)
			continue
		}
		before := joinsNext(prev) && joinsPrev(r)
		n, at := next(i)
		if l := lamAlef[n]; r == 'ل' && l != 0 {
			if before {
				l++
			}
			out = append(out, l)
			out = append(out, in[i+1:at]...)
			prev, i = n, at
			continue
		}
		f := forms[r]
		after := joinsNext(r) && joinsPrev(n)
		switch {
		case f.n == 0:
			out = append(out, r)
		case before && after:
			out = append(out, f.first+3)
		case after:
			out = append(out, f.first+2)
		case before:
			out = append(out, f.first+1)
		default:
			out = append(out, f.first)
		}
		prev = r
	}
	return out
}

func rtlRune(r rune) bool {
	return (r >= 0x590 && r < 0x8FF && !unicode.IsDigit(r) && !mark(r)) || (r >= 0xFB1D && r <= 0xFEFC)
}

// rtl tells whether a line starts from the right: its first letter decides.
func rtl(s string) bool {
	for _, r := range s {
		if rtlRune(r) {
			return true
		}
		if unicode.IsLetter(r) {
			return false
		}
	}
	return false
}

var mirrored = map[rune]rune{'(': ')', ')': '(', '[': ']', ']': '[', '{': '}', '}': '{', '<': '>', '>': '<', '«': '»', '»': '«'}

// visual returns a line's characters from left to right as they are drawn. It is a short form of the
// Unicode bidi algorithm: letters and numbers set a level, and what stands between takes the level of
// its neighbours when they agree, or that of the line.
func visual(s string) []rune {
	in := shape([]rune(s))
	mixed := false
	for _, r := range in {
		mixed = mixed || rtlRune(r)
	}
	if !mixed {
		return in
	}
	base := 0
	if rtl(s) {
		base = 1
	}
	level := make([]int, len(in))
	right := base == 1 // the last letter was a right-to-left one
	for i, r := range in {
		switch {
		case rtlRune(r):
			level[i], right = 1, true
		case unicode.IsLetter(r):
			level[i], right = base*2, false
		case unicode.IsDigit(r):
			level[i] = base * 2
			if right {
				level[i] = 2
			}
		case mark(r) && i > 0:
			level[i] = level[i-1]
		default:
			level[i] = -1
		}
	}
	for i := 0; i < len(in); {
		if level[i] >= 0 {
			i++
			continue
		}
		j := i
		for j < len(in) && level[j] < 0 {
			j++
		}
		l := base
		if i > 0 && j < len(in) && (level[i-1] == level[j] || base == 0 && level[i-1] > 0 && level[j] > 0) {
			l = min(level[i-1], level[j])
			// A comma between two numbers belongs to them. Any other gap between numbers does not.
			if l == 2 && in[i] == ' ' && !unicode.IsLetter(in[i-1]) && !unicode.IsLetter(in[j]) {
				l = 1
			}
		}
		for ; i < j; i++ {
			level[i] = l
		}
	}
	for l := 2; l > 0; l-- {
		for i := 0; i < len(in); {
			if level[i] < l {
				i++
				continue
			}
			j := i
			for j < len(in) && level[j] >= l {
				j++
			}
			for a, b := i, j-1; a < b; a, b = a+1, b-1 {
				in[a], in[b], level[a], level[b] = in[b], in[a], level[b], level[a]
			}
			i = j
		}
	}
	for i, r := range in {
		if m := mirrored[r]; m != 0 && level[i] == 1 {
			in[i] = m
		}
	}
	return in
}

// arabicKeys is the standard Arabic (101) keyboard on US keys. The Zero has no [ ] ; ' , . / ` keys
// without sym, so the letters that live there also come on shift. It matches shared/arabic/arabic_keys.h.
var arabicKeys = map[rune]string{
	'q': "ض", 'w': "ص", 'e': "ث", 'r': "ق", 't': "ف", 'y': "غ", 'u': "ع", 'i': "ه", 'o': "خ", 'p': "ح", '[': "ج", ']': "د",
	'a': "ش", 's': "س", 'd': "ي", 'f': "ب", 'g': "ل", 'h': "ا", 'j': "ت", 'k': "ن", 'l': "م", ';': "ك", '\'': "ط",
	'z': "ئ", 'x': "ء", 'c': "ؤ", 'v': "ر", 'b': "لا", 'n': "ى", 'm': "ة", ',': "و", '.': "ز", '/': "ظ", '`': "ذ", '?': "؟",
	'P': "ج", 'O': "د", 'L': "ك", 'K': "ط", 'M': "و", 'N': "ز", 'B': "ظ", 'V': "ذ", 'H': "أ", 'Y': "إ", 'J': "آ", 'G': "لأ", 'T': "لإ",
	'Q': "\u064B", 'W': "\u064C", 'E': "\u064E", 'R': "\u064F", 'A': "\u0650", 'S': "\u064D", 'D': "\u0652", 'U': "\u0651", 'I': "÷",
	'F': "ب", 'Z': "ئ", 'X': "ء", 'C': "ؤ",
}
