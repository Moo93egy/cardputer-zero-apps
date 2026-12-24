package ui

import (
	"image/png"
	"os"
	"path/filepath"
	"testing"
	"time"

	"zeronod/engine"
	"zeronod/link"
)

func press(a *App, keys ...string) {
	for _, k := range keys {
		if r := []rune(k); len(r) == 1 {
			a.Key(Key{Ch: r[0]})
		} else {
			a.Key(Key{Name: k})
		}
	}
}

func typed(a *App, s string) {
	for _, r := range s {
		a.Key(Key{Ch: r})
	}
}

func ready(a *App) { a.shown = time.Now().Add(-time.Second) }

// record remembers what the screen sends.
type record struct{ sent []engine.Command }

func (r *record) Send(_ string, c engine.Command) error { r.sent = append(r.sent, c); return nil }
func (r *record) Code() string                          { return "ABCD-EFGH-JKLM" }
func (r *record) CloseCode()                            {}
func (r *record) Forget(string) error                   { return nil }
func (r *record) last() engine.Command                  { return r.sent[len(r.sent)-1] }

func connected(t *testing.T) (*App, *record, link.PC) {
	r := &record{}
	a := NewApp(r, t.TempDir())
	pc := link.PC{ID: "pc", Name: "Dell"}
	a.State(pc, true)
	a.Event(pc, engine.Event{T: "machine", Machine: &engine.Machine{Name: "Dell", Claude: true, Folders: []string{"/a", "/b"}}})
	a.Event(pc, engine.Event{T: "sessions", Sessions: []engine.Session{{ID: "s1", Title: "One", State: engine.Idle, Open: true, Folder: "/a"}, {ID: "s2", Title: "Two", State: engine.Working, Hosted: true, Folder: "/b"}}})
	return a, r, pc
}

func TestTypingNeverAnswers(t *testing.T) {
	a, r, pc := connected(t)
	press(a, "enter") // the working session comes first
	if a.sid != "s2" {
		t.Fatal("opened", a.sid)
	}
	typed(a, "plea")
	a.Event(pc, engine.Event{T: "ask", Ask: &engine.Ask{ID: "q", SID: "s2", Tool: "Bash", Title: "Run?", Always: "Bash(ls:*)"}})
	typed(a, "se allow yes")
	if a.at != chat || a.input.String() != "please allow yes" {
		t.Fatal("typing was interrupted:", a.at, a.input.String())
	}
	press(a, "tab", "enter") // too soon
	if a.at != asking {
		t.Fatal("answered by a key that came too early")
	}
	ready(a)
	a.Key(Key{Name: "enter", Repeat: true})
	if a.at != asking {
		t.Fatal("answered by a held key")
	}
	press(a, "right", "enter")
	if c := r.last(); c.T != "answer" || c.ID != "q" || c.Choice != "always" {
		t.Fatalf("%+v", c)
	}
}

func TestDenyWithReason(t *testing.T) {
	a, r, pc := connected(t)
	press(a, "enter")
	a.Event(pc, engine.Event{T: "ask", Ask: &engine.Ask{ID: "q", SID: "s2", Tool: "Bash"}})
	press(a, "tab")
	ready(a)
	press(a, "c", "c", "enter")
	typed(a, "use npm")
	press(a, "enter")
	if c := r.last(); c.Choice != "deny" || c.Text != "use npm" {
		t.Fatalf("%+v", c)
	}
}

func TestQuestions(t *testing.T) {
	a, r, pc := connected(t)
	press(a, "enter")
	a.Event(pc, engine.Event{T: "ask", Ask: &engine.Ask{ID: "q", SID: "s2", Questions: []engine.Question{
		{Question: "Which?", Multi: true, Options: []engine.Option{{Label: "A"}, {Label: "B"}, {Label: "C"}}},
		{Question: "Name?", Options: []engine.Option{{Label: "X"}}}}}})
	press(a, "tab")
	ready(a)
	press(a, " ", "x", "x", " ", "enter")
	ready(a)
	press(a, "x", "enter")
	typed(a, "Zed")
	press(a, "enter")
	if c := r.last(); c.Choice != "allow" || c.Answers["Which?"] != "A, C" || c.Answers["Name?"] != "Zed" {
		t.Fatalf("%+v", c)
	}
}

func TestAnsweredElsewhere(t *testing.T) {
	a, _, pc := connected(t)
	press(a, "enter")
	a.Event(pc, engine.Event{T: "ask", Ask: &engine.Ask{ID: "q", SID: "s2"}})
	press(a, "tab")
	a.Event(pc, engine.Event{T: "askdone", Text: "q"})
	if a.at != chat || a.askFor("pc", "s2") != nil {
		t.Fatal("the prompt stayed")
	}
}

func TestCopyIsConfirmed(t *testing.T) {
	a, r, pc := connected(t)
	press(a, "x", "enter")
	typed(a, "go on")
	press(a, "enter")
	if r.last().T == "send" {
		t.Fatal("sent without asking")
	}
	press(a, "enter")
	if c := r.last(); c.T != "send" || !c.Copy || c.SID != "s1" || c.Text != "go on" {
		t.Fatalf("%+v", c)
	}
	a.Event(pc, engine.Event{T: "moved", SID: "s9", Text: "s1"})
	a.Event(pc, engine.Event{T: "items", SID: "s9", Items: []engine.Item{{K: engine.KText, S: "ok"}}})
	if a.sid != "s9" || len(a.items) != 1 {
		t.Fatal("did not follow the copy")
	}
}

func TestSettingsStay(t *testing.T) {
	a, _, _ := connected(t)
	press(a, "s", "right", "down", "right")
	b := NewApp(&record{}, filepath.Dir(a.file))
	if b.set.Mode != "acceptEdits" || b.set.Model != "opus" {
		t.Fatalf("%+v", b.set)
	}
}

// Pictures of all screens: ZERONOD_SHOTS=folder go test ./ui -run Shots
func TestShots(t *testing.T) {
	dir := os.Getenv("ZERONOD_SHOTS")
	if dir == "" {
		dir = t.TempDir()
	}
	a := NewApp(&record{}, t.TempDir())
	a.Address = func() string { return "192.168.178.123" }
	n := 0
	shot := func(name string) {
		n++
		f, err := os.Create(filepath.Join(dir, name+".png"))
		if err != nil {
			t.Fatal(err)
		}
		defer f.Close()
		if err := png.Encode(f, a.Draw()); err != nil {
			t.Fatal(err)
		}
	}
	shot("01-start")
	press(a, "p")
	shot("02-pair")
	press(a, "esc", "t")
	shot("03-home")
	press(a, "enter")
	shot("04-ask")
	press(a, "esc")
	shot("05-chat-banner")
	press(a, "tab")
	ready(a)
	press(a, "right", "right", "enter")
	typed(a, "Use flexbox instead")
	shot("06-why")
	press(a, "enter")
	shot("07-chat")
	press(a, "esc", "enter")
	shot("08-question")
	press(a, "esc", "esc", "down", "down", "down", "enter")
	press(a, "lang")
	typed(a, "lvpfh")
	shot("09-arabic")
	press(a, "lang", "esc", "x", "x", "enter")
	shot("10-tests")
	press(a, "esc", "n")
	shot("11-new")
	press(a, "esc", "s")
	shot("12-settings")
	press(a, "esc", "h")
	shot("13-help")
	press(a, "esc", "x", "x", "enter")
	a.items = append(a.items, engine.Item{K: engine.KText, S: "```go\nfunc main() {\n\tfmt.Println(\"hello world, this is a long line of code to wrap\")\n}\n```\nA long answer that wraps over more than one line, so the spacing between lines can be checked."})
	a.linesOf = -1
	typed(a, "A message that is long enough to need more than one line in the box at the bottom of the screen")
	shot("14-long")
	press(a, "up", "up")
	shot("15-scrolled")
	a.confirm = "copy"
	shot("16-copy")
	a.confirm = ""
	press(a, "esc", "x", "x", "x", "x", "enter")
	shot("17-cloud")
	press(a, "tab")
	shot("18-link")
	press(a, "esc", "esc", "n", "c")
	shot("19-new-cloud")
}

func TestArabic(t *testing.T) {
	for in, want := range map[string]string{
		"abc":      "abc",
		"سلام":     "\ufee1\ufefc\ufeb3",
		"عدد 123":  "123 \ufea9\ufeaa\ufecb",
		"سلام (a)": "(a) \ufee1\ufefc\ufeb3",
	} {
		if got := string(visual(in)); got != want {
			t.Errorf("%q: %+q, want %+q", in, got, want)
		}
	}
}

func TestCloudChat(t *testing.T) {
	a, r, pc := connected(t)
	press(a, "n", "c", "x", "enter")
	typed(a, "do it")
	press(a, "enter")
	if c := r.last(); !c.Cloud || c.Folder != "/b" || c.Text != "do it" || c.SID != "" {
		t.Fatalf("%+v", c)
	}
	a.Event(pc, engine.Event{T: "error", Text: "sign in first"})
	if a.input.String() != "do it" {
		t.Fatal("the text is lost")
	}
	press(a, "enter")
	a.Event(pc, engine.Event{T: "moved", SID: "session_1"})
	a.Event(pc, engine.Event{T: "sessions", Sessions: []engine.Session{{ID: "session_1", Cloud: "https://claude.ai/code/session_1"}}})
	press(a, "tab")
	if a.sid != "session_1" || a.confirm != "link" {
		t.Fatal(a.sid, a.confirm)
	}
}
