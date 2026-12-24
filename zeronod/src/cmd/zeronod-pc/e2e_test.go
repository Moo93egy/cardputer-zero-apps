package main

import (
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/aymanbagabas/go-pty"

	"zeronod/engine"
	"zeronod/link"
)

// This test runs the real claude program and the real helper against a small stand-in for the Claude API,
// with this test in the place of the Zero. It needs no account:
//
//	ZERONOD_E2E=/path/to/claude go test ./cmd/zeronod-pc
func TestRealClaude(t *testing.T) {
	claude := os.Getenv("ZERONOD_E2E")
	if claude == "" {
		t.Skip("ZERONOD_E2E is not set")
	}
	api := httptest.NewServer(http.HandlerFunc(fakeAPI))
	defer api.Close()
	home, err := os.MkdirTemp("", "zeronod-e2e")
	must(t, err)
	home, err = filepath.EvalSymlinks(home) // Claude Code stores the real path
	must(t, err)
	defer os.RemoveAll(home)
	project := filepath.Join(home, "project")
	os.MkdirAll(filepath.Join(home, ".claude"), 0o700)
	os.MkdirAll(project, 0o755)
	os.WriteFile(filepath.Join(home, ".claude", "settings.json"), []byte(`{"permissions":{"defaultMode":"default"}}`), 0o600)
	projectKey := filepath.ToSlash(project)
	conf, _ := json.Marshal(map[string]any{"hasCompletedOnboarding": true, "theme": "dark",
		"customApiKeyResponses": map[string]any{"approved": []string{"sk-ant-mock"}},
		"projects":              map[string]any{projectKey: map[string]any{"hasTrustDialogAccepted": true}}})
	os.WriteFile(filepath.Join(home, ".claude.json"), conf, 0o600)
	var env []string
	for _, v := range os.Environ() {
		if !strings.HasPrefix(v, "CLAUDE") && !strings.HasPrefix(v, "ANTHROPIC") && !strings.HasPrefix(v, "XDG") { // this test may itself run in Claude Code
			env = append(env, v)
		}
	}
	env = append(env, "HOME="+home, "USERPROFILE="+home, "APPDATA="+filepath.Join(home, "appdata"), "TERM=xterm-256color",
		"ANTHROPIC_BASE_URL="+api.URL, "ANTHROPIC_API_KEY=sk-ant-mock", "DISABLE_AUTOUPDATER=1",
		"CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC=1", "ZERONOD_CLAUDE="+claude, "no_proxy=127.0.0.1", "NO_PROXY=127.0.0.1")

	bin := filepath.Join(home, "zeronod-pc.exe")
	if out, err := exec.Command("go", "build", "-o", bin, ".").CombinedOutput(); err != nil {
		t.Fatal(string(out))
	}
	helper := func(arg ...string) string {
		c := exec.Command(bin, arg...)
		c.Env, c.Dir = env, home
		f, _ := os.Create(filepath.Join(home, "out"))
		defer f.Close()
		c.Stdout, c.Stderr = f, f
		err := c.Run()
		b, _ := os.ReadFile(f.Name())
		t.Logf("%s: %v\n%s", arg[0], err, b)
		return string(b)
	}

	z := &zero{t: t}
	z.start()
	helper("pair", "127.0.0.1", z.Code())
	defer helper("stop")
	z.wait("machine", func(e engine.Event) bool { return e.T == "machine" && e.Machine.Claude })
	pc := z.PCs()[0].ID
	send := func(c engine.Command) { t.Helper(); z.mark(); must(t, z.Send(pc, c)) }
	ask := func(what string, ok func(*engine.Ask) bool) *engine.Ask {
		t.Helper()
		return z.wait("ask "+what, func(e engine.Event) bool { return e.T == "ask" && ok(e.Ask) }).Ask
	}
	text := func(s string) engine.Event {
		t.Helper()
		return z.wait("text "+s, func(e engine.Event) bool {
			for _, i := range e.Items {
				if strings.Contains(i.S, s) {
					return true
				}
			}
			return false
		})
	}
	state := func(id, st string, open bool) {
		t.Helper()
		z.wait("state "+st, func(e engine.Event) bool {
			for _, s := range e.Sessions {
				if s.ID == id && s.State == st && s.Open == open {
					return true
				}
			}
			return false
		})
	}

	t.Log("a chat that the Zero starts")
	send(engine.Command{T: "send", Folder: project, Text: "please run it"})
	id := z.wait("moved", func(e engine.Event) bool { return e.T == "moved" }).SID
	a := ask("bash", func(a *engine.Ask) bool { return a.Tool == "Bash" && a.SID == id })
	if !strings.Contains(a.Detail[0].S, "touch ran.txt") {
		t.Fatalf("%+v", a)
	}
	send(engine.Command{T: "answer", ID: a.ID, Choice: "deny", Text: "use another way"})
	text("tool said: use another way")
	if _, err := os.Stat(filepath.Join(project, "ran.txt")); err == nil {
		t.Fatal("ran although it was denied")
	}
	send(engine.Command{T: "send", SID: id, Text: "please run it"})
	a = ask("bash", func(a *engine.Ask) bool { return a.Tool == "Bash" })
	send(engine.Command{T: "answer", ID: a.ID, Choice: "allow"})
	text("tool said:")
	if _, err := os.Stat(filepath.Join(project, "ran.txt")); err != nil {
		t.Fatal("did not run after allow")
	}
	send(engine.Command{T: "send", SID: id, Text: "a quiz"})
	a = ask("question", func(a *engine.Ask) bool { return len(a.Questions) == 1 })
	send(engine.Command{T: "answer", ID: a.ID, Choice: "allow", Answers: map[string]string{"Which color?": "Blue"}})
	text("Blue")
	send(engine.Command{T: "send", SID: id, Text: "a slow one"})
	z.wait("delta", func(e engine.Event) bool { return e.T == "delta" })
	send(engine.Command{T: "stop", SID: id})
	text("Stopped")

	t.Log("the helper starts again and goes on with the same chat")
	helper("stop")
	z.wait("down", func(e engine.Event) bool { return e.T == "down" })
	z.mark()
	helper("start")
	z.wait("machine", func(e engine.Event) bool { return e.T == "machine" })
	send(engine.Command{T: "open", SID: id})
	text("please run it")
	send(engine.Command{T: "send", SID: id, Text: "hello again"})
	text("mock answer to: hello again")

	t.Log("a chat in a terminal on the PC")
	const sid = "11111111-2222-4333-8444-555555555555"
	z.mark()
	term, err := pty.New()
	must(t, err)
	defer term.Close()
	term.Resize(120, 40)
	window := term.Command(claude, "--session-id", sid, "please run it")
	window.Env, window.Dir = env, project
	must(t, window.Start())
	defer func() { window.Process.Kill(); window.Wait() }()
	go io.Copy(io.Discard, term)
	a = ask("in the terminal", func(a *engine.Ask) bool { return a.SID == sid })
	os.Remove(filepath.Join(project, "ran.txt"))
	send(engine.Command{T: "open", SID: sid})
	send(engine.Command{T: "answer", ID: a.ID, Choice: "allow"})
	text("tool said:")
	if _, err := os.Stat(filepath.Join(project, "ran.txt")); err != nil {
		t.Fatal("the terminal did not take the answer")
	}
	state(sid, engine.Idle, true)

	t.Log("an answer in the terminal takes the question off the Zero")
	z.mark()
	io.WriteString(term, "please run it")
	time.Sleep(500 * time.Millisecond)
	io.WriteString(term, "\r")
	a = ask("in the terminal", func(a *engine.Ask) bool { return a.SID == sid })
	time.Sleep(4 * time.Second) // keys that come too early are ignored
	io.WriteString(term, "\r")
	z.wait("askdone", func(e engine.Event) bool { return e.T == "askdone" && e.Text == a.ID })

	t.Log("a message to it goes to a copy")
	state(sid, engine.Idle, true)
	send(engine.Command{T: "send", SID: sid, Text: "from the Zero"})
	z.wait("refusal", func(e engine.Event) bool { return e.T == "error" })
	send(engine.Command{T: "send", SID: sid, Text: "from the Zero", Copy: true})
	if m := z.wait("moved", func(e engine.Event) bool { return e.T == "moved" }); m.Text != sid || m.SID == sid {
		t.Fatalf("%+v", m)
	}
	text("mock answer to: from the Zero")

	helper("unpair")
	b, _ := os.ReadFile(filepath.Join(home, ".claude", "settings.json"))
	if strings.Contains(string(b), "zeronod") || !strings.Contains(string(b), "defaultMode") {
		t.Fatalf("settings after unpair: %s", b)
	}
}

func must(t *testing.T, err error) {
	t.Helper()
	if err != nil {
		t.Fatal(err)
	}
}

// zero records what arrives, so that the test can wait for it.
type zero struct {
	link.Server
	t    *testing.T
	mu   sync.Mutex
	got  []engine.Event
	from int
}

func (z *zero) start() {
	z.Name, z.Dir = "zero", z.t.TempDir()
	put := func(e engine.Event) { z.mu.Lock(); z.got = append(z.got, e); z.mu.Unlock() }
	z.Event = func(_ link.PC, e engine.Event) { put(e) }
	z.State = func(pc link.PC, up bool) {
		if up {
			z.Send(pc.ID, engine.Command{T: "hello"})
		} else {
			put(engine.Event{T: "down"})
		}
	}
	must(z.t, z.Listen(z.t.Context()))
}

func (z *zero) mark() { z.mu.Lock(); z.from = len(z.got); z.mu.Unlock() }

func (z *zero) wait(what string, ok func(engine.Event) bool) engine.Event {
	z.t.Helper()
	for range 150 {
		z.mu.Lock()
		for _, e := range z.got[z.from:] {
			if ok(e) {
				z.mu.Unlock()
				return e
			}
		}
		z.mu.Unlock()
		time.Sleep(100 * time.Millisecond)
	}
	b, _ := json.Marshal(z.got[z.from:])
	z.t.Fatalf("no %s. Got:\n%.2500s", what, b)
	return engine.Event{}
}

// fakeAPI answers like the Messages API: a word in the last message decides what "Claude" does.
func fakeAPI(w http.ResponseWriter, r *http.Request) {
	var q struct {
		Messages []struct {
			Role    string          `json:"role"`
			Content json.RawMessage `json:"content"`
		} `json:"messages"`
		Tools  []any `json:"tools"`
		Stream bool  `json:"stream"`
	}
	json.NewDecoder(r.Body).Decode(&q)
	if !strings.HasSuffix(r.URL.Path, "/messages") || len(q.Messages) == 0 {
		io.WriteString(w, `{"input_tokens":1}`)
		return
	}
	var blocks []struct {
		Type    string `json:"type"`
		Text    string `json:"text"`
		Content any    `json:"content"`
	}
	n := len(q.Messages) - 1
	for n > 0 && q.Messages[n].Role != "user" { // Claude Code adds notes with the role "system"
		n--
	}
	raw := q.Messages[n].Content
	last, result := "", ""
	if json.Unmarshal(raw, &blocks) != nil {
		json.Unmarshal(raw, &last)
	}
	for _, b := range blocks {
		if b.Type == "tool_result" {
			result = fmt.Sprint(b.Content)
		} else if b.Type == "text" && !strings.Contains(b.Text, "<system-reminder>") {
			last = b.Text
		}
	}
	tool, input, answer := "", "", "mock answer to: "+last
	switch {
	case result != "":
		answer = "tool said: " + result
	case len(q.Tools) == 0:
	case strings.Contains(last, "run it"):
		tool, input = "Bash", `{"command":"touch ran.txt","description":"Make a file"}`
	case strings.Contains(last, "quiz"):
		tool, input = "AskUserQuestion", `{"questions":[{"question":"Which color?","header":"Color","multiSelect":false,"options":[{"label":"Red","description":"warm"},{"label":"Blue","description":"cold"}]}]}`
	case strings.Contains(last, "slow"):
		answer = strings.Repeat("word ", 300)
	}
	id := time.Now().UnixNano()
	start, reason := `{"type":"text","text":""}`, "end_turn"
	if tool != "" {
		start, reason = fmt.Sprintf(`{"type":"tool_use","id":"toolu_%d","name":%q,"input":{}}`, id, tool), "tool_use"
	}
	if !q.Stream {
		b, _ := json.Marshal(answer)
		fmt.Fprintf(w, `{"id":"msg_%d","type":"message","role":"assistant","model":"mock","content":[{"type":"text","text":%s}],"stop_reason":"end_turn","usage":{"input_tokens":1,"output_tokens":1}}`, id, b)
		return
	}
	w.Header().Set("Content-Type", "text/event-stream")
	event := func(kind, rest string) {
		fmt.Fprintf(w, "event: %s\ndata: {\"type\":%q%s}\n\n", kind, kind, rest)
		w.(http.Flusher).Flush()
	}
	event("message_start", fmt.Sprintf(`,"message":{"id":"msg_%d","type":"message","role":"assistant","model":"mock","content":[],"stop_reason":null,"usage":{"input_tokens":1,"output_tokens":1}}`, id))
	event("content_block_start", `,"index":0,"content_block":`+start)
	if tool != "" {
		b, _ := json.Marshal(input)
		event("content_block_delta", `,"index":0,"delta":{"type":"input_json_delta","partial_json":`+string(b)+`}`)
	} else {
		for _, word := range strings.SplitAfter(answer, " ") {
			b, _ := json.Marshal(word)
			event("content_block_delta", `,"index":0,"delta":{"type":"text_delta","text":`+string(b)+`}`)
			if r.Context().Err() != nil {
				return
			}
			time.Sleep(20 * time.Millisecond)
		}
	}
	event("content_block_stop", `,"index":0`)
	event("message_delta", `,"delta":{"stop_reason":"`+reason+`","stop_sequence":null},"usage":{"output_tokens":1}`)
	event("message_stop", "")
}
