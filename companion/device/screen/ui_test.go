package screen

import (
	"net"
	"net/http"
	"path/filepath"
	"testing"
	"time"
)

func TestLeaving(t *testing.T) {
	loadFonts()
	sock := filepath.Join(t.TempDir(), "s")
	l, err := net.Listen("unix", sock)
	if err != nil {
		t.Fatal(err)
	}
	go http.Serve(l, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { w.Write([]byte(`{"name":"Zero"}`)) }))
	u := &ui{c: newClient(sock)}
	u.refresh()
	if u.err != nil {
		t.Fatal(u.err)
	}
	if !u.key(kEsc) || u.hint || u.esc.IsZero() {
		t.Fatal("ESC down only starts the clock")
	}
	if !u.key(kEscUp) || !u.hint || !u.esc.IsZero() {
		t.Fatal("a short ESC explains how to leave")
	}
	u.draw()
	u.key(kRight)
	if u.hint || u.page != pgInfo {
		t.Fatal("another key only closes the explanation")
	}
	if !u.key(kEnter) {
		t.Fatal("ENTER leaves without the explanation")
	}
	u.key(kEsc)
	u.key(kEscUp)
	if u.key(kEnter) {
		t.Fatal("ENTER does not leave")
	}
	u.esc = time.Now().Add(-2 * time.Second)
	u.draw()
}
