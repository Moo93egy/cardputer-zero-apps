package engine

import (
	"encoding/json"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestInstallHooksKeepsOtherSettings(t *testing.T) {
	dir := t.TempDir()
	t.Setenv("CLAUDE_CONFIG_DIR", dir)
	file := filepath.Join(dir, "settings.json")
	before := `{"model":"opus","big":12345678901234567890,"hooks":{"Stop":[{"hooks":[{"type":"command","command":"say \"a && b\""}]}]}}`
	os.WriteFile(file, []byte(before), 0o600)
	for range 2 { // a second time replaces our entries
		if err := InstallHooks(HookURL("127.0.0.1:1234", "secret")); err != nil {
			t.Fatal(err)
		}
	}
	b, _ := os.ReadFile(file)
	if n := strings.Count(string(b), "/zeronod/secret"); n != len(hookEvents) {
		t.Fatalf("%d entries:\n%s", n, b)
	}
	if err := InstallHooks(""); err != nil {
		t.Fatal(err)
	}
	b, _ = os.ReadFile(file)
	var x, y any
	json.Unmarshal(b, &x)
	json.Unmarshal([]byte(before), &y)
	p, _ := json.Marshal(x)
	q, _ := json.Marshal(y)
	if string(p) != string(q) || !strings.Contains(string(b), "12345678901234567890") || !strings.Contains(string(b), "&&") {
		t.Fatalf("settings changed:\n%s", b)
	}
	if b, _ = os.ReadFile(file + ".before-zeronod"); string(b) != before {
		t.Fatal("the copy is not the first version")
	}
}

func TestInstallHooksLeavesBrokenFile(t *testing.T) {
	dir := t.TempDir()
	t.Setenv("CLAUDE_CONFIG_DIR", dir)
	file := filepath.Join(dir, "settings.json")
	os.WriteFile(file, []byte(`{"model": // comment`), 0o600)
	if InstallHooks("http://127.0.0.1:1/zeronod/x") == nil {
		t.Fatal("no error")
	}
	if b, _ := os.ReadFile(file); string(b) != `{"model": // comment` {
		t.Fatal("the file was changed")
	}
}

func TestDecision(t *testing.T) {
	in := json.RawMessage(`{"command":"ls"}`)
	all := []suggestion{{Type: "setMode", Mode: "bypassPermissions"}, {Type: "addRules", Behavior: "allow", Destination: "userSettings", Rules: []rule{{"Bash", "ls:*"}}}}
	text := func(c Command) string { b, _ := json.Marshal(decision(in, all, c)); return string(b) }
	if s := text(Command{Choice: "allow"}); strings.Contains(s, "updatedPermissions") {
		t.Error("allow once gave a rule:", s)
	}
	if s := text(Command{Choice: "always"}); !strings.Contains(s, `"destination":"session"`) || strings.Contains(s, "bypass") || strings.Contains(s, "userSettings") {
		t.Error("always:", s)
	}
	for _, c := range []string{"deny", "", "yes"} {
		if s := text(Command{Choice: c}); !strings.Contains(s, `"behavior":"deny"`) {
			t.Error(c, s)
		}
	}
	if s := text(Command{Choice: "allow", Answers: map[string]string{"Which?": "A"}}); !strings.Contains(s, `"answers":{"Which?":"A"}`) || !strings.Contains(s, `"command":"ls"`) {
		t.Error("answers:", s)
	}
}

func TestDiff(t *testing.T) {
	in := json.RawMessage(`{"old_string":"a\nb\nc","new_string":"a\nx\ny\nc"}`)
	if s := diffOf("Edit", in); s != "-b\n+x\n+y" {
		t.Errorf("%q", s)
	}
}
