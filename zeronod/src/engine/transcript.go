package engine

import (
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"sort"
	"strings"
)

const (
	maxItem    = 4000 // characters of one item that travel to the screen
	maxDetail  = 8000
	maxHistory = 80
	tailBytes  = 768 << 10
	maxListed  = 40
)

// record is one line of a session transcript, or one message of claude's stream-json output.
type record struct {
	Type        string `json:"type"`
	Subtype     string `json:"subtype"`
	CWD         string `json:"cwd"`
	IsMeta      bool   `json:"isMeta"`
	IsSidechain bool   `json:"isSidechain"`
	Parent      string `json:"parent_tool_use_id"`
	CustomTitle string `json:"customTitle"`
	AITitle     string `json:"aiTitle"`
	Message     struct {
		Content json.RawMessage `json:"content"`
	} `json:"message"`
}

type block struct {
	Type      string          `json:"type"`
	Text      string          `json:"text"`
	ID        string          `json:"id"`
	Name      string          `json:"name"`
	Input     json.RawMessage `json:"input"`
	ToolUseID string          `json:"tool_use_id"`
	Content   json.RawMessage `json:"content"`
	IsError   bool            `json:"is_error"`
}

// blocks reads message content, which is a string or a list.
func blocks(raw json.RawMessage) []block {
	var s string
	if json.Unmarshal(raw, &s) == nil {
		return []block{{Type: "text", Text: s}}
	}
	var b []block
	json.Unmarshal(raw, &b)
	return b
}

func clip(s string, n int) string {
	r := []rune(s)
	if len(r) <= n {
		return s
	}
	return string(r[:n]) + fmt.Sprintf("\n… %d more characters", len(r)-n)
}

// personText drops the text that Claude Code itself puts into the person's turn.
func personText(s string) string {
	s = strings.TrimSpace(s)
	if strings.HasPrefix(s, "<") || strings.HasPrefix(s, "Caveat:") || strings.HasPrefix(s, "[SYSTEM NOTIFICATION") {
		return ""
	}
	return s
}

// items turns a record into what the screen shows. withPerson is false for live output, where the
// person's own messages were already shown when they were sent.
func (r *record) items(withPerson bool) []Item {
	if r.IsMeta || r.IsSidechain || r.Parent != "" {
		return nil
	}
	var out []Item
	add := func(k, s string) {
		if s = strings.TrimSpace(s); s != "" {
			out = append(out, Item{k, clip(s, maxItem)})
		}
	}
	switch r.Type {
	case "assistant":
		for _, b := range blocks(r.Message.Content) {
			switch b.Type {
			case "text":
				add(KText, b.Text)
			case "tool_use":
				add(KTool, toolTitle(b.Name, b.Input))
				if d := diffOf(b.Name, b.Input); d != "" {
					add(KDiff, d)
				}
			}
		}
	case "user":
		for _, b := range blocks(r.Message.Content) {
			switch b.Type {
			case "text":
				if withPerson {
					add(KUser, personText(b.Text))
				}
			case "tool_result":
				k := KResult
				if b.IsError {
					k = KErr
				}
				var t []string
				for _, c := range blocks(b.Content) {
					if c.Type == "text" {
						t = append(t, c.Text)
					}
				}
				add(k, strings.Join(t, "\n"))
			}
		}
	case "system":
		if r.Subtype == "compact_boundary" {
			add(KInfo, "Older messages were summarised")
		}
	}
	return out
}

func field(in json.RawMessage, names ...string) string {
	var m map[string]any
	json.Unmarshal(in, &m)
	for _, n := range names {
		if s, ok := m[n].(string); ok && s != "" {
			return s
		}
	}
	return ""
}

func toolTitle(name string, in json.RawMessage) string {
	s := field(in, "command", "file_path", "notebook_path", "path", "pattern", "url", "query", "description", "skill")
	if name == "AskUserQuestion" {
		s = "asked you a question"
	}
	s = strings.Join(strings.Fields(s), " ")
	if s == "" {
		return name
	}
	return name + ": " + clip(s, 300)
}

// diffOf shows an edit as lines that start with - and +.
func diffOf(name string, in json.RawMessage) string {
	type edit struct {
		Old string `json:"old_string"`
		New string `json:"new_string"`
	}
	var v struct {
		edit
		Content string `json:"content"`
		Edits   []edit `json:"edits"`
	}
	if json.Unmarshal(in, &v) != nil {
		return ""
	}
	switch name {
	case "Write":
		return prefixed("+", v.Content)
	case "Edit":
		v.Edits = []edit{v.edit}
	case "MultiEdit":
	default:
		return ""
	}
	var parts []string
	for _, e := range v.Edits {
		o, n := strings.Split(e.Old, "\n"), strings.Split(e.New, "\n")
		for len(o) > 0 && len(n) > 0 && o[0] == n[0] {
			o, n = o[1:], n[1:]
		}
		for len(o) > 0 && len(n) > 0 && o[len(o)-1] == n[len(n)-1] {
			o, n = o[:len(o)-1], n[:len(n)-1]
		}
		var p []string
		if len(o) > 0 && e.Old != "" {
			p = append(p, prefixed("-", strings.Join(o, "\n")))
		}
		if len(n) > 0 && e.New != "" {
			p = append(p, prefixed("+", strings.Join(n, "\n")))
		}
		parts = append(parts, strings.Join(p, "\n"))
	}
	return strings.Join(parts, "\n")
}

func prefixed(sign, s string) string {
	return sign + strings.ReplaceAll(strings.TrimSuffix(s, "\n"), "\n", "\n"+sign)
}

// detail is everything a person needs to see before they allow a tool call.
func detail(name string, in json.RawMessage) []Item {
	var out []Item
	add := func(k, s string) {
		if s != "" {
			out = append(out, Item{k, clip(s, maxDetail)})
		}
	}
	switch name {
	case "Bash", "PowerShell":
		add(KTool, field(in, "command"))
		add(KInfo, field(in, "description"))
	case "Edit", "MultiEdit", "Write":
		add(KTool, field(in, "file_path"))
		add(KDiff, diffOf(name, in))
	case "ExitPlanMode":
		add(KText, field(in, "plan"))
	default:
		var b bytes.Buffer
		if json.Indent(&b, in, "", "  ") == nil {
			add(KTool, b.String())
		}
	}
	return out
}

// tail reads the end of a transcript as whole lines, and says where the next read starts.
func tail(path string, from int64) (lines [][]byte, next int64) {
	f, err := os.Open(path)
	if err != nil {
		return nil, 0
	}
	defer f.Close()
	st, err := f.Stat()
	if err != nil {
		return nil, 0
	}
	skip := false
	if from < 0 || from > st.Size() {
		if from = st.Size() - tailBytes; from > 0 {
			skip = true // starts inside a line
		} else {
			from = 0
		}
	}
	b, err := io.ReadAll(io.NewSectionReader(f, from, st.Size()-from))
	if err != nil {
		return nil, from
	}
	end := bytes.LastIndexByte(b, '\n') + 1
	next = from + int64(end)
	b = b[:end]
	if skip {
		b = b[bytes.IndexByte(b, '\n')+1:]
	}
	return bytes.Split(bytes.TrimSpace(b), []byte("\n")), next
}

func parse(lines [][]byte, withPerson bool) []Item {
	var out []Item
	for _, l := range lines {
		if !bytes.Contains(l, []byte(`"type":"user"`)) && !bytes.Contains(l, []byte(`"type":"assistant"`)) &&
			!bytes.Contains(l, []byte("compact_boundary")) {
			continue
		}
		var r record
		if json.Unmarshal(l, &r) == nil {
			out = append(out, r.items(withPerson)...)
		}
	}
	return out
}

type fileInfo struct {
	size          int64
	title, folder string
}

// scan lists the newest transcripts under the projects folder.
func (e *Engine) scan() map[string]Session {
	files, _ := filepath.Glob(filepath.Join(e.home, "projects", "*", "*.jsonl"))
	type entry struct {
		path string
		st   os.FileInfo
	}
	var all []entry
	for _, p := range files {
		if st, err := os.Stat(p); err == nil && st.Size() > 0 {
			all = append(all, entry{p, st})
		}
	}
	sort.Slice(all, func(i, j int) bool { return all[i].st.ModTime().After(all[j].st.ModTime()) })
	out := map[string]Session{}
	for _, a := range all[:min(len(all), maxListed)] {
		id := strings.TrimSuffix(filepath.Base(a.path), ".jsonl")
		fi, ok := e.files[a.path]
		if !ok || fi.size != a.st.Size() {
			fi = describe(a.path, fi)
			fi.size = a.st.Size()
			e.files[a.path] = fi
		}
		if fi.title == "" || fi.folder == "" {
			continue // nothing was said yet
		}
		e.paths[id] = a.path
		out[id] = Session{ID: id, Title: fi.title, Folder: fi.folder, State: Idle, Updated: a.st.ModTime().Unix()}
	}
	return out
}

// describe finds the title and folder of a session without reading a large file as a whole.
func describe(path string, old fileInfo) fileInfo {
	f, err := os.Open(path)
	if err != nil {
		return old
	}
	defer f.Close()
	head := make([]byte, 256<<10)
	n, _ := io.ReadFull(f, head)
	out, named := fileInfo{}, false
	look := func(lines [][]byte) {
		for _, l := range lines {
			var r record
			if json.Unmarshal(l, &r) != nil {
				continue
			}
			if out.folder == "" {
				out.folder = r.CWD
			}
			if t := r.CustomTitle; t != "" {
				out.title, named = t, true
			} else if t := r.AITitle; t != "" && !named {
				out.title = t
			}
			if out.title == "" && r.Type == "user" && !r.IsMeta && !r.IsSidechain {
				for _, b := range blocks(r.Message.Content) {
					if t := personText(b.Text); b.Type == "text" && t != "" {
						out.title = clip(strings.Join(strings.Fields(t), " "), 80)
						break
					}
				}
			}
		}
	}
	look(bytes.Split(head[:n], []byte("\n")))
	if st, err := f.Stat(); err == nil && st.Size() > int64(n) {
		b := make([]byte, 64<<10)
		m, _ := f.ReadAt(b, max(int64(n), st.Size()-int64(len(b))))
		look(bytes.Split(b[:m], []byte("\n")))
	}
	if out.title == "" {
		out.title = old.title
	}
	return out
}
