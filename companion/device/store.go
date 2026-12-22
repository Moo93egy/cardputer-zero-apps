package main

import (
	"encoding/hex"
	"encoding/json"
	"os"
	"path/filepath"
	"sync"
	"time"

	"zerolink/secure"
)

type phone struct {
	ID    string `json:"id"`
	Name  string `json:"name"`
	Key   string `json:"key"`
	Added int64  `json:"added"`
}

type badge struct {
	Name  string `json:"name"`
	Title string `json:"title"`
	Bio   string `json:"bio"`
}

// state is everything ZeroLink remembers, in one file that only the device's user can read.
type state struct {
	mu     sync.Mutex
	dir    string
	ID     string   `json:"id"`
	Phones []phone  `json:"phones"`
	Badge  badge    `json:"badge"`
	Local  []string `json:"local"` // packages installed from a file, which may be removed again
}

func openState(dir string) (*state, error) {
	for _, d := range []string{dir, filepath.Join(dir, "staging"), filepath.Join(dir, "album")} {
		if err := os.MkdirAll(d, 0o700); err != nil {
			return nil, err
		}
	}
	s := &state{dir: dir}
	if b, err := os.ReadFile(filepath.Join(dir, "state.json")); err == nil {
		if err := json.Unmarshal(b, s); err != nil {
			return nil, err
		}
	}
	if s.ID == "" {
		s.ID = hex.EncodeToString(secure.Random(8))
		return s, s.save()
	}
	return s, nil
}

func (s *state) save() error {
	b, _ := json.MarshalIndent(s, "", " ")
	tmp := filepath.Join(s.dir, "state.json.new")
	if err := os.WriteFile(tmp, b, 0o600); err != nil {
		return err
	}
	return os.Rename(tmp, filepath.Join(s.dir, "state.json"))
}

func (s *state) change(f func()) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	f()
	return s.save()
}

func (s *state) key(id string) []byte {
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, p := range s.Phones {
		if p.ID == id {
			k, _ := secure.B64.DecodeString(p.Key)
			return k
		}
	}
	return nil
}

func (s *state) addPhone(name string) phone {
	p := phone{hex.EncodeToString(secure.Random(6)), name, secure.B64.EncodeToString(secure.Random(32)), time.Now().Unix()}
	s.change(func() { s.Phones = append(s.Phones, p) })
	return p
}

func (s *state) phones() []phone {
	s.mu.Lock()
	defer s.mu.Unlock()
	return append([]phone{}, s.Phones...)
}

func (s *state) getBadge() badge {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.Badge
}

func (s *state) isLocal(pkg string) bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, l := range s.Local {
		if l == pkg {
			return true
		}
	}
	return false
}
