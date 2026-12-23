package sysx

import (
	"bytes"
	"context"
	"os/exec"
	"strings"
	"sync"
	"time"
)

// sudoer runs commands as root with the user's own sudo rights. The password lives in memory only.
type sudoer struct {
	mu    sync.Mutex
	pw    string
	until time.Time
	users int // jobs that still need the password
}

const keepPassword = 10 * time.Minute

func (s *sudoer) cached() string {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.users == 0 && time.Now().After(s.until) {
		s.pw = ""
	}
	return s.pw
}

func (s *sudoer) keep(on bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if on {
		s.users++
	} else {
		s.users--
	}
}

// check makes sure run will work, using pw or the remembered password.
func (s *sudoer) check(ctx context.Context, pw string) error {
	if exec.CommandContext(ctx, "sudo", "-n", "-k", "true").Run() == nil {
		return nil
	}
	if pw == "" {
		pw = s.cached()
	}
	if pw == "" {
		return Errf("need_password", "This step needs the password of the Cardputer Zero's user.")
	}
	if strings.ContainsAny(pw, "\n\x00") {
		return Errf("wrong_password", "The password was not accepted.")
	}
	cmd := exec.CommandContext(ctx, "sudo", "-S", "-k", "-p", "", "true")
	cmd.Stdin = strings.NewReader(pw + "\n")
	s.mu.Lock()
	defer s.mu.Unlock()
	if cmd.Run() != nil {
		s.pw = ""
		return Errf("wrong_password", "The password was not accepted.")
	}
	s.pw, s.until = pw, time.Now().Add(keepPassword)
	return nil
}

// run executes a command as root. Call check first.
func (s *sudoer) run(ctx context.Context, stdin []byte, args ...string) ([]byte, error) {
	var cmd *exec.Cmd
	if pw := s.cached(); pw != "" {
		cmd = exec.CommandContext(ctx, "sudo", append([]string{"-S", "-k", "-p", "", "--"}, args...)...)
		stdin = append([]byte(pw+"\n"), stdin...)
	} else {
		cmd = exec.CommandContext(ctx, "sudo", append([]string{"-n", "-k", "--"}, args...)...)
	}
	cmd.Stdin = bytes.NewReader(stdin)
	return cmd.CombinedOutput()
}
