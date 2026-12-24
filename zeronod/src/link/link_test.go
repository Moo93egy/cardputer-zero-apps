package link

import (
	"context"
	"crypto/tls"
	"io"
	"net"
	"strings"
	"testing"
	"time"

	"zeronod/engine"
)

func serve(t *testing.T) (*Server, chan string) {
	log := make(chan string, 100)
	s := &Server{Name: "zero", Dir: t.TempDir(),
		State: func(_ PC, up bool) { log <- map[bool]string{true: "up", false: "down"}[up] },
		Event: func(_ PC, ev engine.Event) { log <- ev.T }}
	if err := s.Listen(t.Context()); err != nil {
		t.Fatal(err)
	}
	return s, log
}

func want(t *testing.T, log chan string, what string) {
	t.Helper()
	select {
	case s := <-log:
		if s != what {
			t.Fatalf("got %q, want %q", s, what)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("no", what)
	}
}

func TestPairAndTalk(t *testing.T) {
	s, log := serve(t)
	ctx := t.Context()
	if _, err := Pair(ctx, "127.0.0.1", "ABCD-EFGH-JKMN", "pc"); err == nil {
		t.Fatal("paired while pairing was closed")
	}
	code := s.Code()
	p, err := Pair(ctx, "127.0.0.1", strings.ToLower(code), "pc")
	if err != nil {
		t.Fatal(err)
	}
	if _, err := Pair(ctx, "127.0.0.1", code, "pc"); err == nil {
		t.Fatal("the code worked twice")
	}
	var c Client
	ran := make(chan engine.Command, 1)
	run, cancel := context.WithCancel(ctx)
	go c.Connect(run, p, "pc", func(c engine.Command) { ran <- c })
	want(t, log, "up")
	s.Send(p.ID, engine.Command{T: "hello"})
	if x := <-ran; x.T != "hello" {
		t.Fatal(x)
	}
	c.Emit(engine.Event{T: "hi"})
	want(t, log, "hi")
	cancel()
	want(t, log, "down")

	bad := p
	bad.Token = "wrong"
	if err := c.Connect(ctx, bad, "pc", nil); err != ErrUnpaired {
		t.Fatal(err)
	}
	bad = p
	bad.Fingerprint = "wrong"
	if err := c.Connect(ctx, bad, "pc", nil); err == nil {
		t.Fatal("connected to another certificate")
	}
	s.Forget(p.ID)
	if err := c.Connect(ctx, p, "pc", nil); err != ErrUnpaired {
		t.Fatal(err)
	}
}

func TestWrongCodesCloseIt(t *testing.T) {
	s, _ := serve(t)
	code := s.Code()
	for range 5 {
		if _, err := Pair(t.Context(), "127.0.0.1", "2222-2222-2222", "pc"); err == nil {
			t.Fatal("paired with a wrong code")
		}
	}
	if _, err := Pair(t.Context(), "127.0.0.1", code, "pc"); err == nil {
		t.Fatal("still open after five wrong codes")
	}
}

// Somebody between the PC and the Zero passes everything on, but has to use a certificate of their own.
func TestManInTheMiddle(t *testing.T) {
	s, _ := serve(t)
	cert, err := certificate(t.TempDir() + "/other.pem")
	if err != nil {
		t.Fatal(err)
	}
	l, err := tls.Listen("tcp", "127.0.0.1:0", &tls.Config{Certificates: []tls.Certificate{cert}})
	if err != nil {
		t.Fatal(err)
	}
	defer l.Close()
	go func() {
		for {
			c, err := l.Accept()
			if err != nil {
				return
			}
			go func(c net.Conn) {
				z, err := tls.Dial("tcp", address("127.0.0.1"), &tls.Config{InsecureSkipVerify: true})
				if err != nil {
					return
				}
				go io.Copy(z, c)
				io.Copy(c, z)
				c.Close()
			}(c)
		}
	}()
	if _, err := Pair(t.Context(), l.Addr().String(), s.Code(), "pc"); err == nil {
		t.Fatal("paired through somebody else")
	}
	if len(s.PCs()) != 0 {
		t.Fatal("the Zero stored it")
	}
}
