//go:build !windows

package engine

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

// The stand-in prints what Claude Code 2.1.358 prints. Whether the real one still does needs a signed-in account.
const fakeClaude = `#!/bin/sh
case "$1" in
--cloud=fail) printf '\033[31mError:\033[8GCloud\033[14Gsessions need a claude.ai sign-in.\033[39m\r\n'; exit 1;;
--cloud=trust) printf ' Trust this folder?\r\n'; sleep 60;;
--cloud=*) [ -t 1 ] || exit 2; printf 'Created cloud session: %s\r\nView: https://claude.ai/code/session_01ABCDEFGHJKLMNOPQRSTU?from=cli\r\n' "${1#--cloud=}";;
-p) [ "$3" = session_01ABCDEFGHJKLMNOPQRSTU ] || exit 3; cat >> "$0.got"; echo '{"ok":true}';;
esac
`

func TestCloud(t *testing.T) {
	dir := t.TempDir()
	claude := filepath.Join(dir, "claude")
	os.WriteFile(claude, []byte(fakeClaude), 0o755)
	t.Setenv("ZERONOD_CLAUDE", claude)
	t.Setenv("CLAUDE_CONFIG_DIR", dir)
	got := make(chan Event, 100)
	config := Config{Dir: dir, Emit: func(e Event) { got <- e }}
	e := New(config)
	e.attached = true
	next := func(kind string) Event {
		t.Helper()
		for {
			select {
			case ev := <-got:
				if ev.T == kind {
					return ev
				}
			case <-time.After(10 * time.Second):
				t.Fatal("no", kind)
			}
		}
	}
	e.Handle(Command{T: "send", Cloud: true, Folder: dir, Text: "fail"})
	if ev := next("error"); ev.Text != "Error: Cloud sessions need a claude.ai sign-in." {
		t.Fatalf("%q", ev.Text)
	}
	e.Handle(Command{T: "send", Cloud: true, Folder: dir, Text: "trust"})
	if ev := next("error"); !strings.Contains(ev.Text, "run claude there once") {
		t.Fatalf("%q", ev.Text)
	}
	e.Handle(Command{T: "send", Cloud: true, Folder: dir, Text: "fix session_99999999999999"})
	id := next("moved").SID
	if id != "session_01ABCDEFGHJKLMNOPQRSTU" {
		t.Fatal(id)
	}
	next("items")
	e.Handle(Command{T: "send", SID: id, Text: "--and more"})
	if ev := next("items"); len(ev.Items) != 3 || ev.Items[1].S != "--and more" {
		t.Fatalf("%+v", ev)
	}
	if b, _ := os.ReadFile(claude + ".got"); string(b) != "--and more" {
		t.Fatalf("%q", b)
	}
	if _, err := startCloud(t.Context(), claude+".CMD", dir, "a & b"); err == nil || !strings.Contains(err.Error(), "npm") {
		t.Fatal(err)
	}
	e = New(config) // after a restart
	e.attached = true
	e.publish()
	if s := next("sessions").Sessions; len(s) != 1 || !strings.HasSuffix(s[0].Cloud, id) {
		t.Fatalf("%+v", s)
	}
}
