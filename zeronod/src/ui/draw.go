package ui

import (
	"fmt"
	"image"
	"image/color"
	"path"
	"strings"
	"time"

	qrcode "github.com/skip2/go-qrcode"

	"zeronod/engine"
)

const page = "https://github.com/Moo93egy/cardputer-zero-apps/tree/main/zeronod"

var (
	bg     = color.RGBA{0x0D, 0x10, 0x17, 255}
	card   = color.RGBA{0x1A, 0x1F, 0x2B, 255}
	chosen = color.RGBA{0x22, 0x3A, 0x5E, 255}
	fg     = color.RGBA{0xF2, 0xF4, 0xF8, 255}
	dim    = color.RGBA{0x93, 0x9C, 0xAD, 255}
	blue   = color.RGBA{0x5A, 0xB0, 0xFF, 255}
	green  = color.RGBA{0x4C, 0xD9, 0x8A, 255}
	amber  = color.RGBA{0xFF, 0xC1, 0x4D, 255}
	red    = color.RGBA{0xFF, 0x7B, 0x72, 255}
	added  = color.RGBA{0x12, 0x30, 0x22, 255}
	gone   = color.RGBA{0x3A, 0x1A, 0x1E, 255}
)

// line is one line of a chat or of an ask, ready to draw.
type line struct {
	t    *typeface
	c    color.Color
	back color.Color
	s    string
	x    int
	rtl  bool
	gap  int // empty space above
}

func (l line) height() int { return l.t.height + l.gap }

func drawLine(img *image.RGBA, l line, y, right int) {
	if l.back != nil {
		fill(img, image.Rect(4, y+l.gap, right, y+l.height()), l.back)
	}
	x := l.x
	if l.rtl {
		x = right - 4 - l.t.width(l.s)
	}
	put(img, l.t, x, y+l.gap+l.t.height-4, l.c, l.s)
}

func paragraph(t *typeface, c, back color.Color, s string, x, w, gap int) []line {
	var out []line
	for _, p := range strings.Split(s, "\n") {
		r := rtl(p)
		for _, part := range t.wrap(p, w) {
			out = append(out, line{t, c, back, part, x, r, gap})
			gap = 0
		}
	}
	return out
}

// markdown shows Claude's text: headings, lists and code blocks. Emphasis marks are left out.
func markdown(s string, w int) []line {
	var out []line
	code, gap := false, 5
	for _, p := range strings.Split(strings.TrimRight(s, "\n"), "\n") {
		t := strings.TrimSpace(p)
		if strings.HasPrefix(t, "```") {
			code = !code
			continue
		}
		var add []line
		switch {
		case code:
			add = paragraph(mono, fg, card, p, 8, w-8, 0)
		case t == "":
			gap = 5
			continue
		case strings.HasPrefix(t, "#"):
			add = paragraph(strong, fg, nil, plainText(strings.TrimLeft(t, "# ")), 6, w, 0)
		case strings.HasPrefix(t, "- ") || strings.HasPrefix(t, "* "):
			add = paragraph(normal, fg, nil, plainText(t[2:]), 16, w-10, 0)
			if !add[0].rtl {
				add[0].s, add[0].x = "• "+add[0].s, 16-normal.width("• ")
			}
		default:
			add = paragraph(normal, fg, nil, plainText(t), 6, w, 0)
		}
		add[0].gap += gap
		gap = 0
		out = append(out, add...)
	}
	return out
}

func plainText(s string) string { return strings.NewReplacer("**", "", "`", "").Replace(s) }

func diffLines(s string, w int) []line {
	var out []line
	for _, p := range strings.Split(s, "\n") {
		c, b := color.Color(fg), color.Color(card)
		if strings.HasPrefix(p, "+") {
			c, b = green, added
		} else if strings.HasPrefix(p, "-") {
			c, b = red, gone
		}
		out = append(out, paragraph(mono, c, b, p, 8, w-8, 0)...)
	}
	return out
}

func shorten(l []line, n int) []line {
	if len(l) <= n+1 {
		return l
	}
	return append(l[:n:n], line{small, dim, card, fmt.Sprintf("… %d more lines", len(l)-n), 8, false, 0})
}

func (a *App) chatLines(w int) []line {
	if a.linesOf == len(a.items) {
		return a.lines
	}
	a.lines, a.linesOf = nil, len(a.items)
	for _, it := range a.items {
		var l []line
		switch it.K {
		case engine.KUser:
			l = paragraph(normal, blue, nil, it.S, 6, w, 6)
		case engine.KText:
			l = markdown(it.S, w)
		case engine.KTool:
			l = shorten(paragraph(mono, amber, nil, it.S, 6, w, 4), 2)
		case engine.KDiff:
			l = shorten(diffLines(it.S, w), 8)
		case engine.KResult:
			l = shorten(paragraph(mono, dim, card, it.S, 8, w-8, 0), 3)
		case engine.KErr:
			l = shorten(paragraph(small, red, nil, it.S, 6, w, 2), 5)
		default:
			l = paragraph(small, dim, nil, it.S, 6, w, 3)
		}
		a.lines = append(a.lines, l...)
	}
	if a.partial != "" {
		a.lines = append(a.lines, markdown(a.partial, w)...)
	}
	return a.lines
}

func (a *App) header(img *image.RGBA, title, right string, c color.Color) {
	w := small.width(right)
	if right != "" {
		put(img, small, W-6-w, 12, c, right)
	}
	put(img, strong, 6, 12, fg, strong.fit(title, W-24-w))
	fill(img, image.Rect(0, 17, W, 18), card)
}

func footer(img *image.RGBA, s string) { put(img, small, 6, H-4, dim, small.fit(s, W-12)) }

func center(img *image.RGBA, t *typeface, y int, c color.Color, s string) {
	put(img, t, max(4, (W-t.width(s))/2), y, c, s)
}

func ago(at int64) string {
	d := time.Since(time.Unix(at, 0))
	switch {
	case d < time.Minute:
		return "now"
	case d < time.Hour:
		return fmt.Sprintf("%dm", int(d.Minutes()))
	case d < 24*time.Hour:
		return fmt.Sprintf("%dh", int(d.Hours()))
	}
	return fmt.Sprintf("%dd", int(d.Hours()/24))
}

func base(folder string) string { return path.Base(strings.ReplaceAll(folder, "\\", "/")) }

func working() string { return "working" + strings.Repeat(".", int(time.Now().UnixMilli()/400%4)) }

func (a *App) Draw() *image.RGBA {
	img := image.NewRGBA(image.Rect(0, 0, W, H))
	fill(img, img.Bounds(), bg)
	switch a.at {
	case home:
		a.drawHome(img)
	case chat:
		a.drawChat(img)
	case asking:
		a.drawAsk(img)
	case starting:
		a.drawStart(img)
	case pairing:
		a.drawPair(img)
	case options:
		a.drawOptions(img)
	case helping:
		a.drawHelp(img)
	}
	if a.toast != "" {
		s := small.fit(a.toast, W-40)
		w := small.width(s)
		box(img, image.Rect((W-w)/2-10, 126, (W+w)/2+10, 146), 8, chosen)
		center(img, small, 140, fg, s)
	}
	return img
}

// window returns the first visible row so that the chosen one is on the screen.
func window(at, rows, fit int) int { return max(0, min(at-fit/2, rows-fit)) }

func (a *App) drawHome(img *image.RGBA) {
	var up []string
	for _, c := range a.computers {
		if c.up {
			up = append(up, c.pc.Name)
		}
	}
	state, c := strings.Join(up, ", "), color.Color(green)
	if len(up) == 0 {
		state, c = "no PC", amber
	}
	a.header(img, "ZeroNod", small.fit(state, 180), c)
	rows := a.rows()
	if len(rows) == 0 {
		switch {
		case len(a.computers) == 0:
			center(img, strong, 62, fg, "Connect your PC or server")
			center(img, small, 82, dim, "Claude Code runs there. The Zero is its remote.")
			center(img, small, 108, blue, "P  connect      T  try the demo")
		case len(up) == 0:
			center(img, strong, 66, fg, "Waiting for "+a.computers[0].pc.Name)
			center(img, small, 86, dim, "It must be on, in the same network, with the helper running")
		default:
			center(img, strong, 66, fg, "No chats yet")
			center(img, small, 86, dim, "Press N to start one")
		}
	}
	a.row = max(0, min(a.row, len(rows)-1))
	const fit = 4
	top := window(a.row, len(rows), fit)
	for i := top; i < min(len(rows), top+fit); i++ {
		s, y := rows[i].s, 21+(i-top)*33
		if i == a.row {
			box(img, image.Rect(3, y, W-3, y+31), 5, chosen)
		}
		label, lc := ago(s.Updated), color.Color(dim)
		switch s.State {
		case engine.Needs:
			label, lc = "needs you", amber
		case engine.Working:
			label, lc = working(), green
		}
		w := small.width(label)
		if s.State == engine.Working {
			w = small.width("working...")
		}
		put(img, small, W-9-w, y+13, lc, label)
		put(img, normal, 9, y+13, fg, normal.fit(s.Title, W-26-w))
		sub := base(s.Folder)
		if len(up) > 1 {
			sub = rows[i].c.pc.Name + ": " + sub
		}
		if s.Cloud != "" {
			sub += "  ·  in the cloud"
		} else if s.Open && !s.Hosted {
			sub += "  ·  open on the PC"
		}
		if s.Note != "" {
			sub = s.Note
		}
		put(img, small, 9, y+26, dim, small.fit(sub, W-20))
	}
	footer(img, "ENTER open   N new   P connect   S settings   H help")
}

func (a *App) drawChat(img *image.RGBA) {
	s, known := a.session()
	if s.Title != "" {
		a.title = s.Title
	}
	state, c := base(a.folder), color.Color(dim)
	switch {
	case a.computer(a.pc) == nil || !a.computer(a.pc).up:
		state, c = "PC offline", red
	case s.State == engine.Needs:
		state, c = "needs you", amber
	case s.State == engine.Working:
		state, c = working(), green
	case s.Cloud != "" || a.cloud:
		state, c = "cloud", blue
	}
	a.header(img, a.title, small.fit(state, 110), c)

	// Text box, up to three lines, which follows the cursor.
	text := a.input.String()
	r := []rune(text)
	withCursor := string(r[:a.input.cursor]) + "|" + string(r[a.input.cursor:])
	if rtl(text) {
		withCursor = text // a mark inside a joined word would break it
	}
	in := normal.wrap(withCursor, W-40)
	at := 0
	if rtl(text) {
		at = len(in) - 1
	}
	for i, l := range in {
		if strings.Contains(l, "|") {
			at = i
		}
	}
	first := max(0, at-2)
	in = in[first:min(len(in), first+3)]
	bottom := H - 5 - 15*len(in)
	fill(img, image.Rect(0, bottom, W, H), card)
	hint := ""
	if text == "" && a.confirm == "" {
		switch {
		case s.Hosted && s.State == engine.Working:
			hint = "ENTER stops Claude, or type a message"
		case a.waiting:
			hint = "Starting" + strings.TrimPrefix(working(), "working")
		case !known && a.sid == "":
			hint = "What should Claude do in " + base(a.folder) + "?"
		default:
			hint = "Message"
		}
	}
	for i, l := range in {
		x := 6
		if rtl(text) {
			x = W - 26 - normal.width(l)
			if a.input.cursor == len(r) && i == len(in)-1 {
				fill(img, image.Rect(x-3, bottom+3+15*i, x-2, bottom+15+15*i), blue)
			}
		}
		put(img, normal, x, bottom+13+15*i, fg, l)
	}
	if hint != "" {
		put(img, normal, 12, bottom+13, dim, normal.fit(hint, W-50))
	}
	lang := "EN"
	if a.arabic {
		lang = "ع"
	}
	put(img, small, W-20, H-7, dim, lang)

	if a.askFor(a.pc, a.sid) != nil {
		bottom -= 16
		fill(img, image.Rect(0, bottom, W, bottom+16), amber)
		put(img, strong, 6, bottom+12, bg, "Claude needs your answer: press TAB")
	} else if s.State == engine.Needs && s.Note != "" {
		bottom -= 16
		fill(img, image.Rect(0, bottom, W, bottom+16), card)
		put(img, small, 6, bottom+12, amber, small.fit("On the PC: "+s.Note, W-12))
	}
	lines := a.chatLines(W - 18)
	total := 0
	for _, l := range lines {
		total += l.height()
	}
	space := bottom - 20
	skipped, i := 0, len(lines)
	for n := 0; n < a.scroll && i > 0 && total-skipped > space; n++ {
		i--
		skipped += lines[i].height()
	}
	a.scroll = len(lines) - i
	area := img.SubImage(image.Rect(0, 19, W, bottom)).(*image.RGBA)
	y := bottom - 2
	if total <= space {
		y = 19 + total
	}
	for i--; i >= 0 && y > 19; i-- {
		y -= lines[i].height()
		drawLine(area, lines[i], y, W-8)
	}
	if total > space {
		h := max(10, space*space/total)
		top := 19 + (space-h)*(total-space-min(skipped, total-space))/(total-space)
		fill(img, image.Rect(W-4, top, W-2, top+h), dim)
	}
	switch a.confirm {
	case "link":
		box(img, image.Rect(20, 24, W-20, 146), 8, blue)
		box(img, image.Rect(21, 25, W-21, 145), 7, card)
		code := qr(img, s.Cloud, W-28, 32)
		for i, l := range small.wrap("Scan this with your phone to read Claude's answers and to answer its questions.", code-40) {
			put(img, small, 30, 60+14*i, fg, l)
		}
	case "stop":
		dialog(img, "Stop Claude?", "It stops where it is. The chat stays.", "ENTER stop    ESC go on")
	case "copy":
		dialog(img, "This chat is open on the PC", "Two windows can't share one chat, so a copy goes on here.", "ENTER continue a copy    ESC back")
	}
}

func dialog(img *image.RGBA, title, text, keys string) {
	l := small.wrap(text, 256)
	h := 50 + 13*len(l)
	y := (H - h) / 2
	box(img, image.Rect(20, y, W-20, y+h), 8, blue)
	box(img, image.Rect(21, y+1, W-21, y+h-1), 7, card)
	center(img, strong, y+18, fg, title)
	for i, s := range l {
		center(img, small, y+33+13*i, dim, s)
	}
	center(img, small, y+h-9, blue, keys)
}

func (a *App) drawEntry(img *image.RGBA, title string) {
	put(img, strong, 6, 34, fg, title)
	box(img, image.Rect(4, 42, W-4, 140), 5, card)
	entry := a.input.String()
	if !rtl(entry) {
		r := a.input
		entry = string(r.r[:r.cursor]) + "|" + string(r.r[r.cursor:])
	}
	l := normal.wrap(entry, W-24)
	for i, s := range l[max(0, len(l)-6):] {
		x := 10
		if rtl(a.input.String()) {
			x = W - 10 - normal.width(s)
		}
		put(img, normal, x, 56+15*i, fg, s)
	}
	footer(img, "ENTER send   ESC back   SHIFT+SPACE Arabic")
}

func (a *App) drawAsk(img *image.RGBA) {
	who := ""
	if c := a.computer(a.askPC); c != nil {
		who = c.pc.Name
		for _, s := range c.sessions {
			if s.ID == a.ask.SID {
				who = base(s.Folder)
			}
		}
	}
	who = small.fit(who, 110)
	if len(a.ask.Questions) > 0 {
		a.drawQuestion(img, who)
		return
	}
	a.header(img, a.ask.Title, who, dim)
	if a.why {
		a.drawEntry(img, "What should Claude do instead?")
		return
	}
	var lines []line
	for _, it := range a.ask.Detail {
		switch it.K {
		case engine.KText:
			lines = append(lines, markdown(it.S, W-18)...)
		case engine.KDiff:
			lines = append(lines, diffLines(it.S, W-18)...)
		case engine.KTool:
			lines = append(lines, paragraph(mono, amber, nil, it.S, 6, W-18, 2)...)
		default:
			lines = append(lines, paragraph(small, dim, nil, it.S, 6, W-18, 3)...)
		}
	}
	const bottom = 122
	a.most = 0
	for n, h := len(lines)-1, 0; n >= 0; n-- {
		if h += lines[n].height(); h > bottom-20 {
			a.most = n + 1
			break
		}
	}
	a.down = min(a.down, a.most)
	area := img.SubImage(image.Rect(0, 19, W, bottom)).(*image.RGBA)
	y := 19
	for _, l := range lines[a.down:] {
		if y >= bottom {
			break
		}
		drawLine(area, l, y, W-8)
		y += l.height()
	}
	chips := a.chips()
	fill(img, image.Rect(0, bottom, W, H), card)
	if a.down < a.most {
		put(img, small, 6, bottom+12, amber, "There is more: X scrolls down")
	} else {
		put(img, small, 6, bottom+12, dim, small.fit(chips[a.choice].help, W-12))
	}
	x := 6
	for i, c := range chips {
		w := normal.width(c.label) + 16
		b, t := color.Color(bg), color.Color(dim)
		if i == a.choice {
			b, t = blue, bg
			if c.label == "No" || c.label == "Say why" {
				b = amber
			}
		}
		box(img, image.Rect(x, bottom+17, x+w, bottom+34), 6, b)
		put(img, normal, x+8, bottom+29, t, c.label)
		x += w + 5
	}
	put(img, small, 6, H-3, dim, "Z C choose   ENTER confirm   F X scroll   ESC later")
}

func (a *App) drawQuestion(img *image.RGBA, who string) {
	q := a.ask.Questions[a.quest]
	title := q.Header
	if title == "" {
		title = "Question"
	}
	if n := len(a.ask.Questions); n > 1 {
		title += fmt.Sprintf("  %d/%d", a.quest+1, n)
	}
	a.header(img, title, who, dim)
	if a.why {
		a.drawEntry(img, "Your answer")
		return
	}
	y := 20
	for _, l := range first(paragraph(strong, fg, nil, q.Question, 6, W-14, 0), 3) {
		drawLine(img, l, y, W-4)
		y += l.height()
	}
	y += 3
	labels := make([]string, 0, len(q.Options)+1)
	for i, o := range q.Options {
		mark := ""
		if q.Multi {
			mark = "[  ] "
			if a.picked[i] {
				mark = "[x] "
			}
		}
		labels = append(labels, mark+o.Label)
	}
	labels = append(labels, "Type an answer")
	help := []line{}
	if a.choice < len(q.Options) {
		help = first(paragraph(small, dim, nil, q.Options[a.choice].Description, 6, W-14, 0), 2)
	}
	end := H - 15 - 13*len(help)
	fit := max(1, (end-y)/17)
	top := window(a.choice, len(labels), fit)
	for i := top; i < min(len(labels), top+fit); i++ {
		if i == a.choice {
			box(img, image.Rect(3, y, W-3, y+16), 4, chosen)
		}
		s := normal.fit(labels[i], W-24)
		x := 10
		if rtl(s) {
			x = W - 10 - normal.width(s)
		}
		put(img, normal, x, y+12, fg, s)
		y += 17
	}
	for i, l := range help {
		drawLine(img, l, end+13*i, W-4)
	}
	if q.Multi {
		footer(img, "F X move   SPACE pick   ENTER send   ESC later")
	} else {
		footer(img, "F X move   ENTER answer   ESC later")
	}
}

func first(l []line, n int) []line { return l[:min(len(l), n)] }

func (a *App) drawStart(img *image.RGBA) {
	where, wc := "runs on the PC", color.Color(green)
	if a.inCloud {
		where, wc = "runs in the cloud", blue
	}
	a.header(img, "New chat", where, wc)
	p := a.places()
	if len(p) == 0 {
		center(img, normal, 80, dim, "No PC is connected")
	}
	a.row = max(0, min(a.row, len(p)-1))
	const fit = 4
	top := window(a.row, len(p), fit)
	for i := top; i < min(len(p), top+fit); i++ {
		y := 21 + (i-top)*33
		if i == a.row {
			box(img, image.Rect(3, y, W-3, y+31), 5, chosen)
		}
		put(img, normal, 9, y+13, fg, normal.fit(base(p[i].folder), W-20))
		put(img, small, 9, y+26, dim, small.fit(p[i].c.pc.Name+"  ·  "+p[i].folder, W-20))
	}
	footer(img, "F X folder   Z C PC or cloud   ENTER choose   ESC back")
}

func (a *App) drawPair(img *image.RGBA) {
	a.header(img, "Connect a PC or server", "", dim)
	addr := a.Address()
	if addr == "" {
		center(img, strong, 80, amber, "The Zero is not on a network")
		footer(img, "ESC back")
		return
	}
	if a.code == "" {
		a.code = a.back.Code()
	}
	put(img, small, 6, 32, dim, "Install the helper on the PC (QR code),")
	put(img, small, 6, 45, dim, "or run there if you have it:")
	put(img, mono, 6, 61, amber, "zeronod-pc pair")
	put(img, strong, 6, 84, fg, addr)
	put(img, big, 6, 110, blue, a.code)
	put(img, small, 6, 130, dim, "Both must be in the same network.")
	put(img, small, 6, 143, dim, "The code works once.")
	qr(img, page, W-6, 24)
	footer(img, "N new code   ESC back")
}

func (a *App) drawOptions(img *image.RGBA) {
	a.header(img, "Settings", "", dim)
	mode, model := modes[find(modes, a.set.Mode)], models[find(models, a.set.Model)]
	sound := choice{label: "On", help: "A sound when Claude needs you or is done"}
	if a.set.Mute {
		sound.label = "Off"
	}
	rows := [][3]string{{"Permissions", mode.label, mode.help}, {"Model", model.label, model.help}, {"Sound", sound.label, sound.help}}
	for _, c := range a.computers {
		v, h := "connected", "ENTER removes this computer"
		if !c.up {
			v = "offline"
		}
		if a.confirm == c.pc.ID {
			h = "ENTER again to remove it. Pair again to undo."
		}
		rows = append(rows, [3]string{c.pc.Name, v, h})
	}
	const fit = 5
	top := window(a.row, len(rows), fit)
	for i := top; i < min(len(rows), top+fit); i++ {
		y := 21 + (i-top)*18
		if i == a.row {
			box(img, image.Rect(3, y, W-3, y+17), 4, chosen)
		}
		w := normal.width(rows[i][1])
		put(img, normal, 9, y+13, fg, normal.fit(rows[i][0], W-30-w))
		put(img, normal, W-9-w, y+13, blue, rows[i][1])
	}
	help := rows[a.row][2]
	if a.row < 2 {
		put(img, small, 6, 130, dim, "For chats you start or continue from the Zero:")
	}
	put(img, small, 6, 143, dim, small.fit(help, W-12))
	footer(img, "F X move   Z C change   ESC back")
}

func (a *App) drawHelp(img *image.RGBA) {
	a.header(img, "Keys", "", dim)
	for i, l := range [][2]string{{"F X Z C", "arrows, in lists and questions"}, {"fn + F X", "scroll a chat"}, {"TAB", "answer what Claude asks in a chat"},
		{"ENTER", "send; with no text it stops Claude"}, {"SHIFT+SPACE", "Arabic or English typing"}, {"ESC", "back; Claude goes on working"}} {
		y := 34 + i*17
		put(img, strong, 6, y, blue, l[0])
		put(img, normal, 98, y, fg, l[1])
	}
	footer(img, "Unofficial. Works with Claude Code. Not made by Anthropic.")
}

// qr draws a code with its top right corner at x, y and returns its left side.
func qr(img *image.RGBA, text string, x, y int) int {
	q, err := qrcode.New(text, qrcode.Low)
	if err != nil {
		return x
	}
	m := q.Bitmap()
	const px = 2
	x -= len(m) * px
	fill(img, image.Rect(x, y, x+len(m)*px, y+len(m)*px), color.White)
	for j, r := range m {
		for i, on := range r {
			if on {
				fill(img, image.Rect(x+i*px, y+j*px, x+(i+1)*px, y+(j+1)*px), color.Black)
			}
		}
	}
	return x
}
