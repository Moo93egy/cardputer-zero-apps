package engine

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"time"
)

// Engine holds the state of one computer. All fields below mu are guarded by it.
type Engine struct {
	name   string
	home   string // Claude Code's own folder, ~/.claude
	claude string
	folder string // always offered for new sessions, made when it is used
	dir    string // our own files
	emit   func(Event)

	mu       sync.Mutex
	attached bool // a screen is connected
	files    map[string]fileInfo
	paths    map[string]string // session id -> transcript
	sessions map[string]Session
	open     map[string]string // session id -> state, as `claude agents` reports it
	seen     map[string]state  // what the hooks said last
	hosted   map[string]*hosted
	asks     map[string]*pending
	cloud    []*cloudSession
	watch    string // the session on the screen
	offset   int64
	last     string // the last session list that was sent
}

type state struct {
	state, note string
	at          time.Time
}

type Config struct {
	Name   string
	Folder string
	Dir    string // for our own files
	Emit   func(Event)
}

func ClaudeHome() string {
	if d := os.Getenv("CLAUDE_CONFIG_DIR"); d != "" {
		return d
	}
	h, _ := os.UserHomeDir()
	return filepath.Join(h, ".claude")
}

func New(c Config) *Engine {
	e := &Engine{name: c.Name, dir: c.Dir, home: ClaudeHome(), claude: FindClaude(), folder: c.Folder, emit: c.Emit,
		files: map[string]fileInfo{}, paths: map[string]string{}, sessions: map[string]Session{}, open: map[string]string{},
		seen: map[string]state{}, hosted: map[string]*hosted{}, asks: map[string]*pending{}}
	e.loadCloud()
	return e
}

// Run keeps the session list and the open transcript up to date.
func (e *Engine) Run(ctx context.Context) {
	tick := time.NewTicker(time.Second)
	defer tick.Stop()
	for n := 0; ; n++ {
		e.mu.Lock()
		attached := e.attached
		e.mu.Unlock()
		if attached {
			e.follow()
			if n%3 == 0 {
				e.publish()
			}
			if n%20 == 0 {
				go e.refreshOpen(ctx)
			}
		}
		e.settle()
		select {
		case <-ctx.Done():
			e.mu.Lock()
			var hs []*hosted
			for _, h := range e.hosted {
				hs = append(hs, h)
			}
			e.mu.Unlock()
			var wg sync.WaitGroup
			for _, h := range hs {
				wg.Go(h.end)
			}
			wg.Wait()
			return
		case <-tick.C:
		}
	}
}

// Detach is called when the screen goes away.
func (e *Engine) Detach() {
	e.mu.Lock()
	e.attached, e.watch = false, ""
	e.mu.Unlock()
}

func (e *Engine) program() string {
	e.mu.Lock()
	defer e.mu.Unlock()
	return e.claude
}

// refreshOpen asks Claude Code which sessions are running.
func (e *Engine) refreshOpen(ctx context.Context) {
	claude := e.program()
	if claude == "" {
		return
	}
	ctx, cancel := context.WithTimeout(ctx, 15*time.Second)
	defer cancel()
	began := time.Now()
	cmd := exec.CommandContext(ctx, claude, "agents", "--json")
	hide(cmd)
	b, err := cmd.Output()
	var list []struct {
		ID     string `json:"sessionId"`
		Status string `json:"status"`
	}
	if err != nil || json.Unmarshal(b, &list) != nil {
		return
	}
	open := map[string]string{}
	for _, s := range list {
		st := Working
		switch s.Status {
		case "", "idle":
			st = Idle
		case "waiting":
			st = Needs
		}
		open[s.ID] = st
	}
	e.mu.Lock()
	for id, s := range e.seen {
		if s.at.After(began) {
			open[id] = s.state
		} else if st := open[id]; st != "" && st != s.state {
			delete(e.seen, id) // for example a turn that was interrupted: no hook tells
		} else if st == "" && time.Since(s.at) < 15*time.Minute {
			open[id] = s.state // some apps are not in the list
		}
	}
	e.open = open
	e.mu.Unlock()
}

func (e *Engine) isOpen(id string) bool {
	e.mu.Lock()
	defer e.mu.Unlock()
	return e.open[id] != "" && e.hosted[id] == nil
}

// publish sends the session list if it changed.
func (e *Engine) publish() {
	e.mu.Lock()
	defer e.mu.Unlock()
	if !e.attached {
		return
	}
	e.sessions = e.scan()
	for id, h := range e.hosted {
		s, ok := e.sessions[id]
		if !ok {
			s = Session{ID: id, Title: h.title, Folder: h.folder, Updated: h.used.Unix()}
		}
		s.Hosted, s.State = true, Idle
		if h.busy {
			s.State = Working
		}
		e.sessions[id] = s
	}
	var list []Session
	for _, c := range e.cloud {
		list = append(list, Session{ID: c.ID, Title: c.Title, Folder: c.Folder, State: Idle, Updated: c.Updated, Cloud: c.url()})
	}
	for id, s := range e.sessions {
		if !s.Hosted {
			if st := e.open[id]; st != "" {
				s.Open, s.State = true, st
			}
			if h, ok := e.seen[id]; ok && s.Open {
				s.State, s.Note = h.state, h.note
			}
		}
		for _, p := range e.asks {
			if p.SID == id {
				s.State = Needs
			}
		}
		list = append(list, s)
	}
	sort.Slice(list, func(i, j int) bool {
		if list[i].Updated != list[j].Updated {
			return list[i].Updated > list[j].Updated
		}
		return list[i].ID < list[j].ID
	})
	b, _ := json.Marshal(list)
	if string(b) != e.last {
		e.last = string(b)
		e.emit(Event{T: "sessions", Sessions: list})
	}
}

// show sends an event about a session if that session is on the screen.
func (e *Engine) show(id string, ev Event) {
	e.mu.Lock()
	defer e.mu.Unlock()
	if e.attached && e.watch == id {
		e.emit(ev)
	}
}

// follow sends what other programs added to the transcript on the screen.
func (e *Engine) follow() {
	e.mu.Lock()
	defer e.mu.Unlock()
	if e.watch == "" || e.hosted[e.watch] != nil || e.paths[e.watch] == "" {
		return
	}
	if st, err := os.Stat(e.paths[e.watch]); err != nil || st.Size() == e.offset {
		return
	}
	lines, next := tail(e.paths[e.watch], e.offset)
	e.offset = next
	if it := parse(lines, true); len(it) > 0 {
		e.emit(Event{T: "items", SID: e.watch, Items: it})
	}
}

func (e *Engine) fail(id string, err error) {
	e.emit(Event{T: "error", SID: id, Text: err.Error()})
}

// Handle runs one command from the screen.
func (e *Engine) Handle(c Command) {
	switch c.T {
	case "hello":
		e.hello()
	case "open":
		e.openSession(c.SID)
	case "close":
		e.mu.Lock()
		e.watch = ""
		e.mu.Unlock()
	case "send":
		e.mu.Lock()
		cloud := c.Cloud && c.SID == "" || e.cloudByID(c.SID) != nil
		e.mu.Unlock()
		if cloud {
			go func() { // this takes a while
				if err := e.sendCloud(c); err != nil {
					e.fail(c.SID, err)
				}
			}()
			return
		}
		if err := e.send(c); err != nil {
			e.fail(c.SID, err)
		}
	case "stop":
		e.mu.Lock()
		h := e.hosted[c.SID]
		if h != nil {
			h.stopping = true
		}
		e.mu.Unlock()
		if h == nil {
			e.fail(c.SID, errors.New("Stop it where it runs: this chat was not started from here"))
			return
		}
		h.write(obj{"type": "control_request", "request_id": newID(), "request": obj{"subtype": "interrupt"}})
	case "answer":
		e.mu.Lock()
		p := e.asks[c.ID]
		e.mu.Unlock()
		if p == nil {
			e.emit(Event{T: "askdone", Text: c.ID})
			return
		}
		e.resolve(func(q *pending) bool { return q == p })
		p.answer(c)
	}
}

func (e *Engine) hello() {
	claude := FindClaude()
	e.mu.Lock()
	e.claude = claude // it may have been installed meanwhile
	e.attached, e.last = true, ""
	var asks []*pending
	for _, p := range e.asks {
		asks = append(asks, p)
	}
	e.mu.Unlock()
	e.publish()
	e.mu.Lock()
	var folders []string
	have := map[string]bool{}
	var list []Session
	for _, s := range e.sessions {
		list = append(list, s)
	}
	sort.Slice(list, func(i, j int) bool { return list[i].Updated > list[j].Updated })
	for _, s := range list {
		if st, err := os.Stat(s.Folder); !have[s.Folder] && err == nil && st.IsDir() {
			have[s.Folder] = true
			folders = append(folders, s.Folder)
		}
	}
	e.mu.Unlock()
	if e.folder != "" && !have[e.folder] {
		folders = append(folders, e.folder)
	}
	e.emit(Event{T: "machine", Machine: &Machine{Name: e.name, Claude: claude != "", Folders: folders}})
	for _, p := range asks {
		e.emit(Event{T: "ask", SID: p.SID, Ask: &p.Ask})
	}
}

func (e *Engine) openSession(id string) {
	e.mu.Lock()
	defer e.mu.Unlock()
	e.watch = id
	if c := e.cloudByID(id); c != nil {
		e.emit(Event{T: "items", SID: id, Reset: true, Items: c.items()})
		return
	}
	lines, next := tail(e.paths[id], -1)
	e.offset = next
	it := parse(lines, true)
	e.emit(Event{T: "items", SID: id, Reset: true, Items: it[max(0, len(it)-maxHistory):]})
}

func (e *Engine) send(c Command) error {
	text := strings.TrimSpace(c.Text)
	if text == "" {
		return nil
	}
	if c.SID != "" {
		e.refreshOpen(context.Background())
	}
	e.mu.Lock()
	h, s := e.hosted[c.SID], e.sessions[c.SID]
	e.mu.Unlock()
	if h == nil {
		id, folder, title := c.SID, s.Folder, s.Title
		switch {
		case c.SID == "":
			id, folder, title = newID(), c.Folder, clip(text, 80)
		case folder == "":
			return errors.New("this chat was not found any more")
		case e.isOpen(c.SID):
			if !c.Copy {
				return errors.New("this chat is open in another window")
			}
			id = newID()
		}
		if folder == e.folder {
			if err := os.MkdirAll(folder, 0o755); err != nil {
				return err
			}
		}
		var err error
		if h, err = e.start(id, c.SID, folder, title, c); err != nil {
			return err
		}
		e.mu.Lock()
		e.hosted[id] = h
		e.watch = id
		e.mu.Unlock()
		if id != c.SID { // the screen moves on to the new chat
			e.emit(Event{T: "moved", SID: id, Text: c.SID})
		}
	}
	e.mu.Lock()
	h.busy, h.used = true, time.Now()
	e.mu.Unlock()
	if err := h.say(text); err != nil {
		return fmt.Errorf("Claude Code did not take the message: %w", err)
	}
	e.show(h.id, Event{T: "items", SID: h.id, Items: []Item{{KUser, clip(text, maxItem)}}})
	e.publish()
	return nil
}
