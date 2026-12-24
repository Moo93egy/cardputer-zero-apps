// Package engine watches and runs Claude Code sessions on the computer of the helper. The Zero only uses
// the types in this file.
package engine

// Event goes from an engine to the screen, Command the other way. Both travel as one JSON object per line.
type Event struct {
	T        string    `json:"t"` // machine, sessions, items, delta, moved, ask, askdone, error
	Machine  *Machine  `json:"machine,omitempty"`
	Sessions []Session `json:"sessions,omitempty"`
	SID      string    `json:"sid,omitempty"`
	Reset    bool      `json:"reset,omitempty"` // items replace what the screen has
	Items    []Item    `json:"items,omitempty"`
	Text     string    `json:"text,omitempty"`
	Ask      *Ask      `json:"ask,omitempty"`
}

type Machine struct {
	Name    string   `json:"name"`
	Claude  bool     `json:"claude"` // the claude program was found
	Folders []string `json:"folders"`
}

// Session states.
const (
	Idle    = "idle"
	Working = "working"
	Needs   = "needs"
)

type Session struct {
	ID      string `json:"id"`
	Title   string `json:"title"`
	Folder  string `json:"folder"`
	State   string `json:"state"`
	Open    bool   `json:"open"`   // running in a terminal or another app
	Hosted  bool   `json:"hosted"` // running inside this engine
	Updated int64  `json:"updated"`
	Cloud   string `json:"cloud,omitempty"` // a cloud session: its page on claude.ai
	Note    string `json:"note,omitempty"`  // why it needs the person, when there is no Ask
}

// Item kinds.
const (
	KUser   = "user"
	KText   = "text"
	KTool   = "tool"
	KResult = "result"
	KDiff   = "diff"
	KInfo   = "info"
	KErr    = "err"
)

type Item struct {
	K string `json:"k"`
	S string `json:"s"`
}

type Option struct {
	Label       string `json:"label"`
	Description string `json:"description"`
}

type Question struct {
	Question string   `json:"question"`
	Header   string   `json:"header"`
	Multi    bool     `json:"multiSelect"`
	Options  []Option `json:"options"`
}

// Ask is something Claude is waiting for: a permission, a plan approval or a set of questions.
type Ask struct {
	ID        string     `json:"id"`
	SID       string     `json:"sid"`
	Tool      string     `json:"tool"`
	Title     string     `json:"title"`
	Detail    []Item     `json:"detail"`
	Always    string     `json:"always,omitempty"` // the rule that "allow for this session" adds
	Questions []Question `json:"questions,omitempty"`
}

type Command struct {
	T       string            `json:"t"` // hello, open, close, send, stop, answer
	SID     string            `json:"sid,omitempty"`
	Folder  string            `json:"folder,omitempty"` // send without sid: a new session here
	Text    string            `json:"text,omitempty"`
	Cloud   bool              `json:"cloud,omitempty"` // send without sid: start a cloud session
	Copy    bool              `json:"copy,omitempty"`  // send: continue a copy of a session that is open elsewhere
	Mode    string            `json:"mode,omitempty"`
	Model   string            `json:"model,omitempty"`
	ID      string            `json:"id,omitempty"`     // answer: the ask
	Choice  string            `json:"choice,omitempty"` // answer: allow, always, deny
	Answers map[string]string `json:"answers,omitempty"`
}
