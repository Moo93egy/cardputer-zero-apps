package engine

import (
	"bufio"
	"crypto/rand"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
	"sync"
	"time"
)

// FindClaude returns the claude program, or "".
func FindClaude() string {
	if p := os.Getenv("ZERONOD_CLAUDE"); p != "" {
		return p
	}
	if p, err := exec.LookPath("claude"); err == nil {
		return p
	}
	home, _ := os.UserHomeDir()
	name := "claude"
	if runtime.GOOS == "windows" {
		name += ".exe"
	}
	for _, p := range []string{filepath.Join(home, ".local", "bin", name), "/usr/local/bin/claude", "/opt/homebrew/bin/claude"} {
		if _, err := os.Stat(p); err == nil {
			return p
		}
	}
	return ""
}

func newID() string {
	var b [16]byte
	rand.Read(b[:])
	b[6], b[8] = b[6]&0x0f|0x40, b[8]&0x3f|0x80
	return fmt.Sprintf("%x-%x-%x-%x-%x", b[:4], b[4:6], b[6:8], b[8:10], b[10:])
}

// hosted is a claude program that this engine started. It speaks stream-json on stdin and stdout.
type hosted struct {
	id, folder, title string
	cmd               *exec.Cmd
	in                io.WriteCloser
	mu                sync.Mutex // guards writes to in
	busy              bool       // guarded by Engine.mu, as are the fields below
	stopping          bool
	used              time.Time
	errTail           string
	done              chan struct{}
}

func (h *hosted) write(v any) error {
	b, err := json.Marshal(v)
	if err != nil {
		return err
	}
	h.mu.Lock()
	defer h.mu.Unlock()
	_, err = h.in.Write(append(b, '\n'))
	return err
}

func (h *hosted) say(text string) error {
	return h.write(map[string]any{"type": "user", "message": map[string]any{"role": "user", "content": text}})
}

type obj = map[string]any

func (h *hosted) respond(request string, response any) error {
	return h.write(obj{"type": "control_response", "response": obj{"subtype": "success", "request_id": request, "response": response}})
}

// start runs claude for a session: a new one (resume ""), an existing one, or a copy of one.
func (e *Engine) start(id, resume, folder, title string, c Command) (*hosted, error) {
	claude := e.program()
	if claude == "" {
		return nil, errors.New("Claude Code is not installed here")
	}
	if st, err := os.Stat(folder); err != nil || !st.IsDir() {
		return nil, fmt.Errorf("the folder %s is gone", folder)
	}
	args := []string{"-p", "--input-format", "stream-json", "--output-format", "stream-json", "--verbose",
		"--permission-prompt-tool", "stdio", "--include-partial-messages"}
	switch {
	case resume == "":
		args = append(args, "--session-id", id)
	case resume == id:
		args = append(args, "--resume", id)
	default:
		args = append(args, "--resume", resume, "--fork-session", "--session-id", id)
	}
	switch c.Mode {
	case "acceptEdits", "auto", "plan":
		args = append(args, "--permission-mode", c.Mode)
	default:
		args = append(args, "--permission-mode", "default")
	}
	switch c.Model {
	case "opus", "sonnet", "haiku", "fable":
		args = append(args, "--model", c.Model)
	}
	h := &hosted{id: id, folder: folder, title: title, used: time.Now(), done: make(chan struct{})}
	h.cmd = exec.Command(claude, args...)
	h.cmd.Dir = folder
	hide(h.cmd)
	var err error
	if h.in, err = h.cmd.StdinPipe(); err != nil {
		return nil, err
	}
	out, err := h.cmd.StdoutPipe()
	if err != nil {
		return nil, err
	}
	errs, err := h.cmd.StderrPipe()
	if err != nil {
		return nil, err
	}
	if err = h.cmd.Start(); err != nil {
		return nil, err
	}
	var pipes sync.WaitGroup
	pipes.Add(2)
	go func() {
		defer pipes.Done()
		s := bufio.NewScanner(errs)
		for s.Scan() {
			e.mu.Lock()
			h.errTail = clip(s.Text(), 300)
			e.mu.Unlock()
		}
		io.Copy(io.Discard, errs)
	}()
	go func() {
		defer pipes.Done()
		r := bufio.NewReaderSize(out, 64<<10)
		for {
			l, err := r.ReadBytes('\n')
			if len(l) > 1 {
				e.output(h, l)
			}
			if err != nil {
				return
			}
		}
	}()
	go func() {
		pipes.Wait()
		err := h.cmd.Wait()
		close(h.done)
		e.ended(h, err)
	}()
	return h, nil
}

// output handles one line that a hosted claude printed.
func (e *Engine) output(h *hosted, l []byte) {
	var m struct {
		record
		RequestID string `json:"request_id"`
		IsError   bool   `json:"is_error"`
		Result    any    `json:"result"`
		Event     struct {
			Type  string `json:"type"`
			Delta struct {
				Type string `json:"type"`
				Text string `json:"text"`
			} `json:"delta"`
		} `json:"event"`
		Request struct {
			Subtype     string          `json:"subtype"`
			Tool        string          `json:"tool_name"`
			Input       json.RawMessage `json:"input"`
			Suggestions []suggestion    `json:"permission_suggestions"`
		} `json:"request"`
	}
	if json.Unmarshal(l, &m) != nil {
		return
	}
	switch m.Type {
	case "stream_event":
		if m.Parent == "" && m.Event.Delta.Type == "text_delta" {
			e.show(h.id, Event{T: "delta", SID: h.id, Text: m.Event.Delta.Text})
		}
	case "assistant", "user", "system":
		if it := m.items(false); len(it) > 0 {
			e.show(h.id, Event{T: "items", SID: h.id, Items: it})
		}
	case "control_request":
		if m.Request.Subtype != "can_use_tool" {
			return
		}
		input, suggestions, request := m.Request.Input, m.Request.Suggestions, m.RequestID
		e.ask(&pending{Ask: newAsk(h.id, m.Request.Tool, input, suggestions), request: request, hosted: h, input: input,
			answer: func(c Command) { h.respond(request, decision(input, suggestions, c)) }})
	case "control_cancel_request":
		e.resolve(func(p *pending) bool { return p.hosted == h && p.request == m.RequestID })
	case "result":
		if m.IsError || m.Subtype != "success" {
			text, _ := m.Result.(string)
			if text == "" {
				text = "Claude stopped: " + strings.ReplaceAll(m.Subtype, "_", " ")
			}
			e.mu.Lock()
			quiet := h.stopping
			e.mu.Unlock()
			if quiet {
				e.show(h.id, Event{T: "items", SID: h.id, Items: []Item{{KInfo, "Stopped"}}})
			} else {
				e.show(h.id, Event{T: "items", SID: h.id, Items: []Item{{KErr, clip(text, maxItem)}}})
			}
		}
		e.mu.Lock()
		h.busy, h.stopping, h.used = false, false, time.Now()
		e.mu.Unlock()
		e.publish()
	}
}

func (e *Engine) ended(h *hosted, err error) {
	e.resolve(func(p *pending) bool { return p.hosted == h })
	e.mu.Lock()
	if e.hosted[h.id] == h {
		delete(e.hosted, h.id)
	}
	busy, text := h.busy, h.errTail
	if e.watch == h.id {
		_, e.offset = tail(e.paths[h.id], -1)
	}
	e.mu.Unlock()
	if busy {
		if text == "" && err != nil {
			text = err.Error()
		}
		e.show(h.id, Event{T: "items", SID: h.id, Items: []Item{{KErr, strings.TrimSpace("Claude Code ended. " + text)}}})
	}
	e.publish()
}

// end lets a hosted claude finish, and stops it if it does not.
func (h *hosted) end() {
	h.in.Close()
	select {
	case <-h.done:
	case <-time.After(5 * time.Second):
		h.cmd.Process.Kill()
		<-h.done // otherwise Claude Code still lists it as open
	}
}
