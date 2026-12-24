package engine

import (
	"context"
	"encoding/json"
	"errors"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"sync"
	"time"

	"github.com/aymanbagabas/go-pty"
)

// Claude Code can start a cloud session and pass messages to it, but it has no command that lists cloud
// sessions or reads their answers. So the helper remembers the ones it started, with what was sent.
type cloudSession struct {
	ID      string   `json:"id"`
	Title   string   `json:"title"`
	Folder  string   `json:"folder"`
	Updated int64    `json:"updated"`
	Sent    []string `json:"sent"`
}

const (
	cloudKept = 20
	cloudNote = "Claude works on this in the cloud. Read its answers in the Claude app under Code. TAB shows a QR code that opens it."
)

func (c *cloudSession) url() string { return "https://claude.ai/code/" + c.ID }

func (e *Engine) cloudFile() string { return filepath.Join(e.dir, "cloud.json") }

func (e *Engine) loadCloud() {
	if b, err := os.ReadFile(e.cloudFile()); err == nil {
		json.Unmarshal(b, &e.cloud)
	}
}

// cloudByID needs e.mu.
func (e *Engine) cloudByID(id string) *cloudSession {
	for _, c := range e.cloud {
		if c.ID == id {
			return c
		}
	}
	return nil
}

// saveCloud needs e.mu.
func (e *Engine) saveCloud() error {
	slices.SortFunc(e.cloud, func(a, b *cloudSession) int { return int(b.Updated - a.Updated) })
	e.cloud = e.cloud[:min(len(e.cloud), cloudKept)]
	b, _ := json.Marshal(e.cloud)
	return os.WriteFile(e.cloudFile(), b, 0o600)
}

func (c *cloudSession) items() []Item {
	var out []Item
	for _, s := range c.Sent {
		out = append(out, Item{KUser, s})
	}
	return append(out, Item{KInfo, cloudNote})
}

func (e *Engine) sendCloud(c Command) error {
	text := strings.TrimSpace(c.Text)
	if text == "" {
		return nil
	}
	claude := e.program()
	if claude == "" {
		return errors.New("Claude Code is not installed here")
	}
	ctx, cancel := context.WithTimeout(context.Background(), 3*time.Minute)
	defer cancel()
	started := c.SID == ""
	if !started {
		if err := followUp(ctx, claude, c.SID, text); err != nil {
			return err
		}
	} else {
		id, err := startCloud(ctx, claude, c.Folder, text)
		if err != nil {
			return err
		}
		c.SID = id
		e.mu.Lock()
		e.cloud = append(e.cloud, &cloudSession{ID: id, Title: clip(text, 80), Folder: c.Folder})
		e.mu.Unlock()
	}
	e.mu.Lock()
	s := e.cloudByID(c.SID)
	s.Sent, s.Updated = append(s.Sent, clip(text, maxItem)), time.Now().Unix()
	err := e.saveCloud()
	items := s.items()
	e.mu.Unlock()
	if started {
		e.emit(Event{T: "moved", SID: c.SID})
	}
	e.publish()
	e.emit(Event{T: "items", SID: c.SID, Reset: true, Items: items})
	return err
}

// followUp leaves a message in a cloud session.
func followUp(ctx context.Context, claude, id, text string) error {
	cmd := exec.CommandContext(ctx, claude, "-p", "--cloud", id, "--output-format", "json")
	cmd.Stdin = strings.NewReader(text)
	hide(cmd)
	var errs strings.Builder
	cmd.Stderr = &errs
	out, err := cmd.Output()
	var r struct {
		OK    bool   `json:"ok"`
		Error string `json:"error"`
	}
	json.Unmarshal(out, &r)
	switch {
	case r.OK:
		return nil
	case r.Error != "":
		return errors.New(r.Error)
	case errs.Len() > 0:
		return errors.New(clip(strings.TrimSpace(errs.String()), 400))
	case err != nil:
		return err
	}
	return errors.New("Claude Code did not say whether the message arrived")
}

var (
	cloudID = regexp.MustCompile(`\b(?:session|cse)_[A-Za-z0-9]{8,}`)
	moves   = regexp.MustCompile(`\x1b\[[0-9;]*[GCH]`)
	escapes = regexp.MustCompile(`\x1b(?:\[[0-?]*[ -/]*[@-~]|\][^\x07\x1b]*(?:\x07|\x1b\\)|[ -/]*[0-~])`)
)

// plain turns terminal output into text.
func plain(s string) string {
	s = escapes.ReplaceAllString(moves.ReplaceAllString(s, " "), "")
	var out []string
	for l := range strings.FieldsFuncSeq(s, func(r rune) bool { return r == '\n' || r == '\r' }) {
		if l = strings.Join(strings.Fields(l), " "); l != "" && !slices.Contains(out, l) {
			out = append(out, l)
		}
	}
	return strings.Join(out, "\n")
}

// startCloud creates a cloud session for the repository in folder. Claude Code only does that in a
// terminal, so it gets one.
func startCloud(ctx context.Context, claude, folder, text string) (string, error) {
	if st, err := os.Stat(folder); err != nil || !st.IsDir() {
		return "", errors.New("the folder " + folder + " is gone")
	}
	// Windows runs the npm version of claude through cmd.exe, which would take these as its own.
	if ext := strings.ToLower(filepath.Ext(claude)); (ext == ".cmd" || ext == ".bat") && strings.ContainsAny(text, "\"%&|<>^!\r\n") {
		return "", errors.New("the npm version of Claude Code on Windows can't take \" % & | < > ^ ! in a cloud task. Leave them out, or install Claude Code with its own installer.")
	}
	p, err := pty.New()
	if err != nil {
		return "", err
	}
	defer p.Close()
	p.Resize(300, 50) // wide, so that nothing wraps
	cmd := p.Command(claude, "--cloud="+text)
	cmd.Dir = folder
	if err := cmd.Start(); err != nil {
		return "", err
	}
	var mu sync.Mutex
	var got strings.Builder
	go func() {
		b := make([]byte, 4096)
		for {
			n, err := p.Read(b)
			mu.Lock()
			got.Write(b[:n])
			mu.Unlock()
			if err != nil {
				return
			}
		}
	}()
	ended := make(chan struct{})
	go func() { cmd.Wait(); close(ended) }()
	tick := time.NewTicker(500 * time.Millisecond)
	defer tick.Stop()
	seen, over, late := 0, false, false
	for {
		select {
		case <-ended:
			over = true
			time.Sleep(200 * time.Millisecond) // the last output may still be on its way
		case <-ctx.Done():
			late = true
		case <-tick.C:
		}
		mu.Lock()
		screen := plain(got.String())
		mu.Unlock()
		// The text itself may name a session, so look only at what Claude Code says about the new one.
		id := ""
		if _, rest, ok := strings.Cut(screen, "Created cloud session"); ok {
			if _, link, ok := strings.Cut(rest, "claude.ai/code/"); ok {
				id = cloudID.FindString(link)
			} else if _, link, ok := strings.Cut(rest, "--teleport "); ok {
				id = cloudID.FindString(link)
			}
		}
		if id != "" {
			seen++
		} else if strings.Contains(screen, "rust this folder") { // that is for the person to decide, at the PC
			if !over {
				cmd.Process.Kill()
			}
			return "", errors.New("Claude Code does not trust this folder yet. Open a terminal in " + folder + " on the PC, run claude there once and say yes.")
		}
		if over || late || seen > 6 {
			if !over {
				cmd.Process.Kill()
			}
			if id != "" {
				return id, nil
			}
			if late {
				screen = "no cloud session after 3 minutes. Run this once on the PC: claude --cloud \"test\". The terminal showed: " + screen
			}
			if screen == "" {
				screen = "Claude Code ended without a cloud session"
			}
			return "", errors.New(clip(screen, 500))
		}
	}
}
