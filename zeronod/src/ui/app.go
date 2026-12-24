// Package ui is ZeroNod's screen on the Cardputer Zero.
package ui

import (
	"context"
	"encoding/json"
	"image"
	"os"
	"path/filepath"
	"slices"
	"sort"
	"strings"
	"time"

	"zeronod/engine"
	"zeronod/link"
)

// Backend is what the screen needs from the link. The demo has its own.
type Backend interface {
	Send(pc string, c engine.Command) error
	Code() string
	CloseCode()
	Forget(pc string) error
}

type computer struct {
	pc       link.PC
	up       bool
	info     engine.Machine
	sessions []engine.Session
	asks     []*engine.Ask
}

type settings struct {
	Mode  string `json:"mode"`
	Model string `json:"model"`
	Mute  bool   `json:"mute"`
}

type screen int

const (
	home screen = iota
	chat
	asking
	starting
	pairing
	options
	helping
)

// field is a line of text that the person types.
type field struct {
	r      []rune
	cursor int
}

func (f *field) set(s string)   { f.r = []rune(s); f.cursor = len(f.r) }
func (f *field) String() string { return string(f.r) }
func (f *field) insert(s string) {
	r := []rune(s)
	f.r = slices.Insert(f.r, f.cursor, r...)
	f.cursor += len(r)
}

type App struct {
	Name    string
	Address func() string
	Chime   func(needs bool)

	back      Backend
	file      string // settings
	set       settings
	computers []*computer
	at        screen
	from      screen // where the ask screen returns to
	arabic    bool
	row       int
	toast     string
	toastEnd  time.Time
	leaving   time.Time
	demo      *demo

	// chat
	pc, sid, folder string
	title           string
	items           []engine.Item
	partial         string
	input           field
	scroll          int // lines up from the end
	confirm         string
	cloud           bool   // a new chat runs in the cloud
	waiting         bool   // a new chat was sent and has no id yet
	sent            string // comes back when it could not be sent
	lines           []line // items as drawn, kept until they change
	linesOf         int

	// ask
	ask     *engine.Ask
	askPC   string
	shown   time.Time
	choice  int
	down    int
	most    int // how far the details scroll
	why     bool
	quest   int
	picked  map[int]bool
	answers map[string]string

	inCloud bool // the choice on the "New chat" screen

	code string
	quit bool
}

func NewApp(b Backend, dir string) *App {
	a := &App{back: b, file: filepath.Join(dir, "settings.json"), Address: func() string { return "" }, Chime: func(bool) {}}
	if data, err := os.ReadFile(a.file); err == nil {
		json.Unmarshal(data, &a.set)
	}
	return a
}

func (a *App) say(s string) { a.toast, a.toastEnd = s, time.Now().Add(4*time.Second) }

func (a *App) computer(id string) *computer {
	for _, c := range a.computers {
		if c.pc.ID == id {
			return c
		}
	}
	return nil
}

// Known adds a paired computer.
func (a *App) Known(pc link.PC) {
	if c := a.computer(pc.ID); c != nil {
		c.pc = pc
		return
	}
	a.computers = append(a.computers, &computer{pc: pc})
}

// State tells that a computer connected or went away.
func (a *App) State(pc link.PC, up bool) {
	a.Known(pc)
	c := a.computer(pc.ID)
	c.up = up
	if !up {
		c.asks = nil
		if a.at == asking && a.askPC == pc.ID {
			a.closeAsk("The PC is gone")
		}
		return
	}
	if a.at == pairing {
		a.at, a.code, a.row = home, "", 0
		a.say(pc.Name + " is connected")
	}
	a.back.Send(pc.ID, engine.Command{T: "hello"})
	if a.at != home && a.pc == pc.ID && a.sid != "" {
		a.back.Send(pc.ID, engine.Command{T: "open", SID: a.sid})
	}
}

func (a *App) here(pc, sid string) bool { return a.pc == pc && a.sid == sid }

func (a *App) add(it ...engine.Item) {
	for _, i := range it {
		if i.K == engine.KText {
			a.partial = ""
		}
	}
	a.items = append(a.items, it...)
	if n := len(a.items) - 300; n > 0 {
		a.items = slices.Delete(a.items, 0, n)
	}
	a.linesOf = -1
}

// Event handles one message from a computer.
func (a *App) Event(pc link.PC, ev engine.Event) {
	c := a.computer(pc.ID)
	if c == nil {
		return
	}
	switch ev.T {
	case "machine":
		if ev.Machine != nil {
			c.info = *ev.Machine
		}
	case "sessions":
		was := map[string]string{}
		for _, s := range c.sessions {
			was[s.ID] = s.State
		}
		done, needs := false, false
		for _, s := range ev.Sessions {
			done = done || was[s.ID] == engine.Working && s.State == engine.Idle
			needs = needs || was[s.ID] == engine.Working && s.State == engine.Needs && s.Note != ""
		}
		c.sessions = ev.Sessions
		if (done || needs) && !a.set.Mute {
			a.Chime(needs)
		}
	case "items":
		if !a.here(pc.ID, ev.SID) {
			return
		}
		if ev.Reset {
			a.items, a.partial, a.scroll = nil, "", 0
		}
		a.add(ev.Items...)
	case "delta":
		if a.here(pc.ID, ev.SID) {
			a.partial += ev.Text
			a.linesOf = -1
		}
	case "moved":
		if a.here(pc.ID, ev.Text) && (ev.Text != "" || a.waiting) {
			a.sid, a.waiting = ev.SID, false
		}
	case "ask":
		if ev.Ask == nil || slices.ContainsFunc(c.asks, func(k *engine.Ask) bool { return k.ID == ev.Ask.ID }) {
			return
		}
		c.asks = append(c.asks, ev.Ask)
		if !a.set.Mute {
			a.Chime(true)
		}
	case "askdone":
		c.asks = slices.DeleteFunc(c.asks, func(k *engine.Ask) bool { return k.ID == ev.Text })
		if a.at == asking && a.ask.ID == ev.Text {
			a.closeAsk("This was answered on the PC")
		}
	case "error":
		if a.at == chat && a.here(pc.ID, ev.SID) {
			a.add(engine.Item{K: engine.KErr, S: ev.Text})
			a.waiting = false
			if a.input.String() == "" {
				a.input.set(a.sent)
			}
			a.sent = ""
		} else {
			a.say(ev.Text)
		}
	}
}

type row struct {
	c *computer
	s engine.Session
}

// rows lists all sessions: those that wait for the person first, then those that work.
func (a *App) rows() []row {
	var out []row
	for _, c := range a.computers {
		if c.up {
			for _, s := range c.sessions {
				out = append(out, row{c, s})
			}
		}
	}
	rank := map[string]int{engine.Needs: 0, engine.Working: 1, engine.Idle: 2}
	sort.SliceStable(out, func(i, j int) bool {
		if x, y := rank[out[i].s.State], rank[out[j].s.State]; x != y {
			return x < y
		}
		return out[i].s.Updated > out[j].s.Updated
	})
	return out
}

func (a *App) session() (engine.Session, bool) {
	if c := a.computer(a.pc); c != nil {
		for _, s := range c.sessions {
			if s.ID == a.sid {
				return s, true
			}
		}
	}
	return engine.Session{}, false
}

func (a *App) askFor(pc, sid string) *engine.Ask {
	if c := a.computer(pc); c != nil {
		for _, k := range c.asks {
			if k.SID == sid {
				return k
			}
		}
	}
	return nil
}

func (a *App) send(pc string, c engine.Command) {
	if err := a.back.Send(pc, c); err != nil {
		a.say("The PC is not connected")
	}
}

func (a *App) openChat(pc, sid, folder, title string) {
	a.pc, a.sid, a.folder, a.title, a.at = pc, sid, folder, title, chat
	a.items, a.partial, a.scroll, a.confirm, a.linesOf = nil, "", 0, "", -1
	a.cloud, a.waiting, a.sent = false, false, ""
	a.input.set("")
	if sid != "" {
		a.send(pc, engine.Command{T: "open", SID: sid})
	}
}

func (a *App) openAsk(pc string, k *engine.Ask) {
	a.from, a.at = a.at, asking
	a.ask, a.askPC, a.shown = k, pc, time.Now()
	a.choice, a.down, a.why, a.quest, a.picked, a.answers = 0, 0, false, 0, map[int]bool{}, map[string]string{}
}

func (a *App) closeAsk(why string) {
	a.at, a.ask, a.why = a.from, nil, false
	a.input.set("")
	if why != "" {
		a.say(why)
	}
}

func (a *App) answer(c engine.Command) {
	c.T, c.ID = "answer", a.ask.ID
	pc, id := a.askPC, a.ask.ID
	if m := a.computer(pc); m != nil {
		m.asks = slices.DeleteFunc(m.asks, func(k *engine.Ask) bool { return k.ID == id })
	}
	a.closeAsk("")
	a.send(pc, c)
}

// nav lets F X Z C act as arrows, as in the other apps, on screens without typing.
func nav(k Key) string {
	switch k.Ch {
	case 'f', 'F':
		return "up"
	case 'x', 'X':
		return "down"
	case 'z', 'Z':
		return "left"
	case 'c', 'C':
		return "right"
	}
	return k.Name
}

func (a *App) move(k Key, n int) bool {
	switch nav(k) {
	case "up":
		a.row = max(0, a.row-1)
	case "down":
		a.row = max(0, min(n-1, a.row+1))
	default:
		return false
	}
	return true
}

// edit handles typing. It returns false for keys that are not about the text.
func (a *App) edit(f *field, k Key) bool {
	switch k.Name {
	case "":
		s := string(k.Ch)
		if t := arabicKeys[k.Ch]; a.arabic && t != "" {
			s = t
		}
		f.insert(s)
	case "back":
		if f.cursor > 0 {
			f.r = slices.Delete(f.r, f.cursor-1, f.cursor)
			f.cursor--
		}
	case "left":
		f.cursor = max(0, f.cursor-1)
	case "right":
		f.cursor = min(len(f.r), f.cursor+1)
	case "home":
		f.cursor = 0
	case "end":
		f.cursor = len(f.r)
	case "lang":
		if !k.Repeat {
			a.arabic = !a.arabic
		}
	default:
		return false
	}
	return true
}

// Key handles one key press.
func (a *App) Key(k Key) {
	if k.Repeat && (k.Name == "enter" || k.Name == "esc" || k.Name == "tab") {
		return
	}
	switch a.at {
	case home:
		a.homeKey(k)
	case chat:
		a.chatKey(k)
	case asking:
		a.askKey(k)
	case starting:
		a.startKey(k)
	case options:
		a.optionKey(k)
	case pairing:
		if k.Name == "esc" {
			a.back.CloseCode()
			a.at, a.code = home, ""
		} else if k.Ch == 'n' {
			a.code = a.back.Code()
		}
	case helping:
		a.at = home
	}
}

func (a *App) homeKey(k Key) {
	rows := a.rows()
	if k.Name != "esc" {
		a.leaving = time.Time{}
	}
	if a.move(k, len(rows)) {
		return
	}
	switch {
	case k.Name == "esc":
		if time.Since(a.leaving) < 3*time.Second {
			a.quit = true
		}
		a.leaving = time.Now()
		a.say("ESC again to leave")
	case k.Name == "enter" && a.row < len(rows):
		r := rows[a.row]
		a.openChat(r.c.pc.ID, r.s.ID, r.s.Folder, r.s.Title)
		if q := a.askFor(a.pc, a.sid); q != nil {
			a.openAsk(a.pc, q)
		}
	case k.Ch == 'n':
		a.at, a.row = starting, 0
	case k.Ch == 'p':
		a.at, a.code = pairing, a.back.Code()
	case k.Ch == 's':
		a.at, a.row = options, 0
	case k.Ch == 'h':
		a.at = helping
	case k.Ch == 't' && len(a.computers) == 0:
		a.startDemo()
	}
}

func (a *App) chatKey(k Key) {
	s, _ := a.session()
	if a.confirm == "link" {
		a.confirm = ""
		return
	}
	if a.confirm != "" {
		if k.Name == "enter" {
			if a.confirm == "stop" {
				a.send(a.pc, engine.Command{T: "stop", SID: a.sid})
			} else {
				a.sendText(true)
			}
		}
		if k.Name == "enter" || k.Name == "esc" {
			a.confirm = ""
		}
		return
	}
	switch k.Name {
	case "up":
		a.scroll += 3
	case "down":
		a.scroll -= 3
	case "pgup":
		a.scroll += 8
	case "pgdn":
		a.scroll -= 8
	case "tab":
		if q := a.askFor(a.pc, a.sid); q != nil {
			a.openAsk(a.pc, q)
		} else if s.Cloud != "" {
			a.confirm = "link"
		}
	case "esc":
		a.send(a.pc, engine.Command{T: "close"})
		a.at, a.row, a.sid = home, 0, ""
	case "enter":
		switch {
		case strings.TrimSpace(a.input.String()) != "" && a.waiting:
			a.say("Wait until the new chat has started")
		case strings.TrimSpace(a.input.String()) != "":
			if s.Open && !s.Hosted {
				a.confirm = "copy"
			} else {
				a.sendText(false)
			}
		case s.Hosted && s.State == engine.Working:
			a.confirm = "stop"
		}
	default:
		a.edit(&a.input, k)
	}
	a.scroll = max(0, a.scroll)
}

func (a *App) sendText(copy bool) {
	c := engine.Command{T: "send", SID: a.sid, Folder: a.folder, Text: a.input.String(), Copy: copy, Cloud: a.cloud, Mode: a.set.Mode, Model: a.set.Model}
	if err := a.back.Send(a.pc, c); err != nil {
		a.say("The PC is not connected") // the text stays
		return
	}
	a.sent, a.waiting = a.input.String(), a.sid == ""
	if a.cloud && a.waiting {
		a.add(engine.Item{K: engine.KUser, S: a.sent}, engine.Item{K: engine.KInfo, S: "Starting a cloud session. This can take a minute."})
	}
	a.input.set("")
	a.scroll = 0
}

type chip struct{ label, help string }

func (a *App) chips() []chip {
	if a.ask.Tool == "ExitPlanMode" {
		return []chip{{"Start", "Claude leaves plan mode and starts"}, {"No", "Claude keeps planning"}, {"Say why", "Tell Claude what to change"}}
	}
	out := []chip{{"Allow once", "Only this time"}}
	if a.ask.Always != "" {
		out = append(out, chip{"This session", "Don't ask again for " + a.ask.Always})
	}
	return append(out, chip{"No", "Claude may not do this"}, chip{"Say why", "Say no and tell Claude what to do"})
}

func (a *App) askKey(k Key) {
	if a.why {
		switch k.Name {
		case "esc":
			a.why = false
			a.input.set("")
		case "enter":
			if t := strings.TrimSpace(a.input.String()); t != "" {
				if len(a.ask.Questions) > 0 {
					a.why = false
					a.input.set("")
					a.answerQuestion(t)
				} else {
					a.answer(engine.Command{Choice: "deny", Text: t})
				}
			}
		default:
			a.edit(&a.input, k)
		}
		return
	}
	if k.Name == "esc" {
		a.closeAsk("")
		return
	}
	if time.Since(a.shown) < 400*time.Millisecond { // a key meant for the screen before
		return
	}
	if len(a.ask.Questions) > 0 {
		a.questionKey(k)
		return
	}
	chips := a.chips()
	switch nav(k) {
	case "up":
		a.down = max(0, a.down-1)
	case "down":
		a.down = min(a.most, a.down+1)
	case "pgup":
		a.down = max(0, a.down-5)
	case "pgdn":
		a.down = min(a.most, a.down+5)
	case "left":
		a.choice = max(0, a.choice-1)
	case "right", "tab":
		a.choice = min(len(chips)-1, a.choice+1)
	case "enter":
		switch chips[a.choice].label {
		case "Allow once", "Start":
			a.answer(engine.Command{Choice: "allow"})
		case "This session":
			a.answer(engine.Command{Choice: "always"})
		case "No":
			a.answer(engine.Command{Choice: "deny"})
		case "Say why":
			a.why = true
			a.input.set("")
		}
	}
}

func (a *App) questionKey(k Key) {
	q := a.ask.Questions[a.quest]
	last := len(q.Options) // the row for a typed answer
	switch nav(k) {
	case "up":
		a.choice = max(0, a.choice-1)
	case "down":
		a.choice = min(last, a.choice+1)
	case "enter":
		if a.choice == last {
			a.why = true
			a.input.set("")
			return
		}
		if !q.Multi {
			a.answerQuestion(q.Options[a.choice].Label)
			return
		}
		var all []string
		for i, o := range q.Options {
			if a.picked[i] {
				all = append(all, o.Label)
			}
		}
		if len(all) == 0 {
			a.say("SPACE picks, ENTER sends")
			return
		}
		a.answerQuestion(strings.Join(all, ", "))
	case "":
		if k.Ch == ' ' && q.Multi && a.choice < last {
			a.picked[a.choice] = !a.picked[a.choice]
		}
	}
}

func (a *App) answerQuestion(s string) {
	a.answers[a.ask.Questions[a.quest].Question] = s
	a.quest++
	a.choice, a.picked, a.shown = 0, map[int]bool{}, time.Now()
	if a.quest == len(a.ask.Questions) {
		a.answer(engine.Command{Choice: "allow", Answers: a.answers})
	}
}

type place struct {
	c      *computer
	folder string
}

func (a *App) places() []place {
	var out []place
	for _, c := range a.computers {
		if c.up {
			for _, f := range c.info.Folders {
				out = append(out, place{c, f})
			}
		}
	}
	return out
}

func (a *App) startKey(k Key) {
	p := a.places()
	if a.move(k, len(p)) {
		return
	}
	if n := nav(k); n == "left" || n == "right" || n == "tab" {
		a.inCloud = !a.inCloud
	} else if k.Name == "esc" {
		a.at, a.row = home, 0
	} else if k.Name == "enter" && a.row < len(p) {
		if !p[a.row].c.info.Claude {
			a.say("Claude Code is not installed there")
			return
		}
		a.openChat(p[a.row].c.pc.ID, "", p[a.row].folder, "New chat")
		a.cloud = a.inCloud
	}
}

type choice struct{ value, label, help string }

var modes = []choice{{"", "Ask", "Claude asks before it edits files or runs commands"}, {"acceptEdits", "Accept edits", "Edits files without asking, asks for commands"},
	{"auto", "Auto", "Claude's safety check decides what needs you"}, {"plan", "Plan", "Claude only reads, and shows a plan first"}}

var models = []choice{{"", "Default", "The model your plan uses"}, {"opus", "Opus", ""}, {"sonnet", "Sonnet", ""}, {"haiku", "Haiku", ""}, {"fable", "Fable", ""}}

func find(list []choice, v string) int {
	return max(0, slices.IndexFunc(list, func(c choice) bool { return c.value == v }))
}

func (a *App) optionKey(k Key) {
	if a.move(k, 3+len(a.computers)) {
		a.confirm = ""
		return
	}
	step := 0
	switch nav(k) {
	case "esc":
		a.at, a.row, a.confirm = home, 0, ""
		return
	case "left":
		step = -1
	case "right", "enter":
		step = 1
	default:
		return
	}
	turn := func(list []choice, v *string) { *v = list[(find(list, *v)+step+len(list))%len(list)].value }
	switch a.row {
	case 0:
		turn(modes, &a.set.Mode)
	case 1:
		turn(models, &a.set.Model)
	case 2:
		a.set.Mute = !a.set.Mute
	default:
		if k.Name != "enter" {
			return
		}
		c := a.computers[a.row-3]
		if a.confirm != c.pc.ID {
			a.confirm = c.pc.ID
			return
		}
		if err := a.back.Forget(c.pc.ID); err != nil {
			a.say(err.Error())
			return
		}
		a.computers = slices.DeleteFunc(a.computers, func(o *computer) bool { return o == c })
		a.confirm, a.row = "", 0
		return
	}
	b, _ := json.Marshal(a.set)
	if err := link.WriteFile(a.file, b); err != nil {
		a.say("Settings were not saved: " + err.Error())
	}
}

func (a *App) busy() bool {
	for _, c := range a.computers {
		for _, s := range c.sessions {
			if c.up && s.State == engine.Working {
				return true
			}
		}
	}
	return false
}

// Run shows the app until the person leaves. Work from other goroutines comes in through calls.
func (a *App) Run(ctx context.Context, calls <-chan func()) error {
	fb, err := openFB()
	if err != nil {
		return err
	}
	keys := make(chan Key, 64)
	readKeys(keys)
	tick := time.NewTicker(400 * time.Millisecond)
	defer tick.Stop()
	a.show(fb)
	for n := 0; !a.quit; n++ {
		dirty := true
		select {
		case <-ctx.Done():
			a.quit = true
		case k := <-keys:
			a.Key(k)
		case f := <-calls:
			f()
		case <-tick.C:
			dirty = a.busy() || a.at == pairing || !a.toastEnd.IsZero() ||
				n%5 == 0 // the system's console may have written over the screen
		}
		// Take what else is waiting before the next frame, but keep drawing while text streams in.
		for i := 0; i < 200 && len(keys)+len(calls) > 0 && !a.quit; i++ {
			select {
			case k := <-keys:
				a.Key(k)
			case f := <-calls:
				f()
			default:
			}
		}
		if dirty {
			a.show(fb)
		}
	}
	fb.show(image.NewRGBA(image.Rect(0, 0, W, H)))
	return nil
}

func (a *App) show(fb *framebuffer) {
	if !a.toastEnd.IsZero() && time.Now().After(a.toastEnd) {
		a.toast, a.toastEnd = "", time.Time{}
	}
	fb.show(a.Draw())
}

// Problem shows a message when the app starts.
func (a *App) Problem(s string) { a.toast, a.toastEnd = s, time.Now().Add(20*time.Second) }
