package engine

import (
	"bytes"
	"encoding/json"
	"errors"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"time"
)

// Claude Code calls these hooks over http on this computer only. The path holds a secret, so that a web
// page or another user cannot post to it.
var hookEvents = []string{"PermissionRequest", "PostToolUse", "PostToolUseFailure", "UserPromptSubmit", "Stop", "Notification", "SessionEnd"}

const (
	hookMark    = "/zeronod/" // finds our own entries again
	hookSeconds = 3600
)

type hookInput struct {
	Session     string          `json:"session_id"`
	Transcript  string          `json:"transcript_path"`
	Folder      string          `json:"cwd"`
	Event       string          `json:"hook_event_name"`
	Tool        string          `json:"tool_name"`
	Input       json.RawMessage `json:"tool_input"`
	Kind        string          `json:"notification_type"`
	Message     string          `json:"message"`
	Suggestions []suggestion    `json:"permission_suggestions"`
}

// Hooks answers Claude Code's hook calls.
func (e *Engine) Hooks(secret string) http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("POST "+hookMark+secret, func(w http.ResponseWriter, r *http.Request) {
		var in hookInput
		if json.NewDecoder(http.MaxBytesReader(w, r.Body, 32<<20)).Decode(&in) != nil {
			http.Error(w, "bad request", http.StatusBadRequest)
			return
		}
		w.Header().Set("Content-Type", "application/json")
		json.NewEncoder(w).Encode(e.hook(r, in))
	})
	return mux
}

func (e *Engine) hook(r *http.Request, in hookInput) obj {
	e.mu.Lock()
	ours, attached := e.hosted[in.Session] != nil, e.attached
	if in.Transcript != "" {
		e.paths[in.Session] = in.Transcript
	}
	e.mu.Unlock()
	if ours {
		return obj{} // sessions that run in this engine ask over their own pipe
	}
	mine := func(p *pending) bool { return p.SID == in.Session }
	switch in.Event {
	case "UserPromptSubmit":
		e.resolve(mine)
		e.note(in.Session, Working, "")
	case "PostToolUse", "PostToolUseFailure":
		e.resolve(func(p *pending) bool { return mine(p) && p.Tool == in.Tool && sameJSON(p.input, in.Input) })
		e.note(in.Session, Working, "")
	case "Stop":
		e.resolve(mine)
		e.note(in.Session, Idle, "")
	case "SessionEnd":
		e.resolve(mine)
		e.mu.Lock()
		delete(e.open, in.Session)
		delete(e.seen, in.Session)
		e.mu.Unlock()
		e.publish()
	case "Notification":
		// idle_prompt only says that Claude finished a while ago.
		if in.Kind != "idle_prompt" && in.Kind != "auth_success" && in.Kind != "agent_completed" {
			e.note(in.Session, Needs, in.Message)
		}
	case "PermissionRequest":
		// Without a screen, only a session with its own window may wait here: a script would hang.
		if !attached {
			e.refreshOpen(r.Context())
			if !e.isOpen(in.Session) {
				return obj{}
			}
		}
		e.note(in.Session, Working, "")
		return e.waitForAnswer(r, in)
	}
	return obj{}
}

func (e *Engine) waitForAnswer(r *http.Request, in hookInput) obj {
	reply := make(chan obj, 1)
	p := &pending{Ask: newAsk(in.Session, in.Tool, in.Input, in.Suggestions), input: in.Input, path: in.Transcript}
	if st, err := os.Stat(in.Transcript); err == nil {
		p.offset = st.Size()
	}
	p.answer = func(c Command) {
		reply <- obj{"hookSpecificOutput": obj{"hookEventName": "PermissionRequest", "decision": decision(in.Input, in.Suggestions, c)}}
	}
	over := make(chan struct{})
	p.gone = func() { close(over) }
	e.ask(p)
	select {
	case o := <-reply:
		return o
	case <-r.Context().Done():
	case <-time.After((hookSeconds - 30) * time.Second):
	case <-over:
		select { // an answer from the screen also ends the wait
		case o := <-reply:
			return o
		case <-time.After(2 * time.Second):
			return obj{}
		}
	}
	e.resolve(func(q *pending) bool { return q == p })
	return obj{}
}

// InstallHooks adds our hooks to Claude Code's user settings, or removes them when url is "". Everything
// else in the file stays, and the first change keeps a copy next to it.
func InstallHooks(url string) error {
	path := filepath.Join(ClaudeHome(), "settings.json")
	if real, err := filepath.EvalSymlinks(path); err == nil {
		path = real
	}
	old, err := os.ReadFile(path)
	if err != nil && !errors.Is(err, os.ErrNotExist) {
		return err
	}
	settings := map[string]any{}
	if len(strings.TrimSpace(string(old))) > 0 {
		d := json.NewDecoder(bytes.NewReader(old))
		d.UseNumber()
		if err := d.Decode(&settings); err != nil {
			return errors.New(path + " is not valid JSON, so it was left alone")
		}
	}
	hooks, ok := settings["hooks"].(map[string]any)
	if !ok {
		if settings["hooks"] != nil {
			return errors.New("the hooks in " + path + " have an unknown form, so it was left alone")
		}
		hooks = map[string]any{}
	}
	for name, v := range hooks {
		groups, ok := v.([]any)
		if !ok {
			continue
		}
		var keep []any
		for _, g := range groups {
			if b, _ := json.Marshal(g); !strings.Contains(string(b), hookMark) {
				keep = append(keep, g)
			}
		}
		if len(keep) == 0 {
			delete(hooks, name)
		} else {
			hooks[name] = keep
		}
	}
	if url != "" {
		for _, name := range hookEvents {
			seconds := 5
			if name == "PermissionRequest" {
				seconds = hookSeconds
			}
			groups, _ := hooks[name].([]any)
			hooks[name] = append(groups, obj{"hooks": []any{obj{"type": "http", "url": url, "timeout": seconds}}})
		}
	}
	if len(hooks) == 0 {
		delete(settings, "hooks")
	} else {
		settings["hooks"] = hooks
	}
	var b bytes.Buffer
	enc := json.NewEncoder(&b)
	enc.SetEscapeHTML(false)
	enc.SetIndent("", "  ")
	if err := enc.Encode(settings); err != nil {
		return err
	}
	if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
		return err
	}
	if len(old) > 0 {
		backup := path + ".before-zeronod"
		if _, err := os.Stat(backup); errors.Is(err, os.ErrNotExist) {
			if err := os.WriteFile(backup, old, 0o600); err != nil {
				return err
			}
		}
	}
	tmp := path + ".zeronod-tmp"
	if err := os.WriteFile(tmp, b.Bytes(), 0o600); err != nil {
		return err
	}
	return os.Rename(tmp, path)
}

// HookURL is the address that InstallHooks takes.
func HookURL(addr, secret string) string { return "http://" + addr + hookMark + secret }
