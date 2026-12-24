package engine

import (
	"bytes"
	"encoding/json"
	"strings"
	"time"
)

// pending is an Ask that nobody has answered yet.
type pending struct {
	Ask
	input   json.RawMessage
	request string  // hosted: claude's request id
	hosted  *hosted // nil when the session runs in another program
	path    string  // otherwise its transcript, and where it ended when Claude asked
	offset  int64
	answer  func(Command)
	gone    func() // answered elsewhere
}

type rule struct {
	Tool    string `json:"toolName"`
	Content string `json:"ruleContent,omitempty"`
}

// suggestion is a permission update that Claude Code offers with a request.
type suggestion struct {
	Type        string   `json:"type"`
	Rules       []rule   `json:"rules,omitempty"`
	Behavior    string   `json:"behavior,omitempty"`
	Mode        string   `json:"mode,omitempty"`
	Directories []string `json:"directories,omitempty"`
	Destination string   `json:"destination,omitempty"`
}

// sessionRule keeps only rules that allow something, and only for the running session.
func sessionRule(all []suggestion) (suggestion, string) {
	for _, s := range all {
		if s.Type != "addRules" || s.Behavior != "allow" || len(s.Rules) == 0 {
			continue
		}
		var names []string
		for _, r := range s.Rules {
			if r.Content == "" {
				names = append(names, r.Tool)
			} else {
				names = append(names, r.Tool+"("+r.Content+")")
			}
		}
		s.Destination = "session"
		return s, strings.Join(names, ", ")
	}
	return suggestion{}, ""
}

func newAsk(sid, tool string, in json.RawMessage, all []suggestion) Ask {
	a := Ask{ID: newID(), SID: sid, Tool: tool}
	switch tool {
	case "AskUserQuestion":
		var q struct {
			Questions []Question `json:"questions"`
		}
		json.Unmarshal(in, &q)
		a.Title, a.Questions = "Claude has a question", q.Questions
		return a
	case "ExitPlanMode":
		a.Title, a.Detail = "Start with this plan?", detail(tool, in)
		return a
	case "Bash", "PowerShell":
		a.Title = "Run this command?"
	case "Edit", "MultiEdit":
		a.Title = "Change this file?"
	case "Write":
		a.Title = "Write this file?"
	default:
		a.Title = "Use " + tool + "?"
	}
	a.Detail = detail(tool, in)
	_, a.Always = sessionRule(all)
	return a
}

// decision is the answer in the form that both the permission prompt and the PermissionRequest hook take.
func decision(in json.RawMessage, all []suggestion, c Command) obj {
	if c.Choice != "allow" && c.Choice != "always" {
		text := strings.TrimSpace(c.Text)
		if text == "" {
			text = "The user said no to this. If you can't go on without it, stop and ask what to do instead."
		}
		return obj{"behavior": "deny", "message": text}
	}
	d := obj{"behavior": "allow", "updatedInput": in}
	if len(c.Answers) > 0 {
		var m map[string]any
		json.Unmarshal(in, &m)
		m["answers"] = c.Answers
		d["updatedInput"] = m
	}
	if s, name := sessionRule(all); c.Choice == "always" && name != "" {
		d["updatedPermissions"] = []suggestion{s}
	}
	return d
}

func (e *Engine) ask(p *pending) {
	e.mu.Lock()
	e.asks[p.ID] = p
	attached := e.attached
	e.mu.Unlock()
	if attached {
		e.emit(Event{T: "ask", SID: p.SID, Ask: &p.Ask})
	}
	e.publish()
}

// resolve forgets the asks that match and takes them off the screen.
func (e *Engine) resolve(match func(*pending) bool) {
	e.mu.Lock()
	var out []*pending
	for id, p := range e.asks {
		if match(p) {
			out = append(out, p)
			delete(e.asks, id)
		}
	}
	attached := e.attached
	e.mu.Unlock()
	for _, p := range out {
		if p.gone != nil {
			p.gone()
		}
		if attached {
			e.emit(Event{T: "askdone", SID: p.SID, Text: p.ID})
		}
	}
	if len(out) > 0 {
		e.publish()
	}
}

func sameJSON(a, b json.RawMessage) bool {
	var x, y any
	if json.Unmarshal(a, &x) != nil || json.Unmarshal(b, &y) != nil {
		return false
	}
	p, _ := json.Marshal(x)
	q, _ := json.Marshal(y)
	return bytes.Equal(p, q)
}

// settle notices requests that were answered in the terminal. Claude Code leaves the hook waiting then,
// but it writes the result of the tool call, or of the refusal, to the transcript.
func (e *Engine) settle() {
	e.mu.Lock()
	var list []*pending
	for _, p := range e.asks {
		if p.hosted == nil && p.path != "" {
			list = append(list, p)
		}
	}
	e.mu.Unlock()
	for _, p := range list {
		lines, pos := tail(p.path, max(0, p.offset-tailBytes))
		for _, l := range lines {
			pos -= int64(len(l)) + 1
		}
		calls, answered := map[string]bool{}, false
		for _, l := range lines {
			late := pos >= p.offset // written after Claude asked
			pos += int64(len(l)) + 1
			var r record
			if json.Unmarshal(l, &r) != nil {
				continue
			}
			for _, b := range blocks(r.Message.Content) {
				switch {
				case b.Type == "tool_use" && b.Name == p.Tool && sameJSON(b.Input, p.input):
					calls[b.ID] = true
				case late && b.Type == "tool_result" && calls[b.ToolUseID]:
					answered = true
				}
			}
		}
		if answered {
			e.resolve(func(q *pending) bool { return q == p })
		}
	}
}

func (e *Engine) note(id, st, text string) {
	e.mu.Lock()
	e.seen[id] = state{st, text, time.Now()}
	if e.open[id] == "" {
		e.open[id] = st
	}
	e.mu.Unlock()
	e.publish()
}
