package main

import (
	"context"
	"embed"
	"fmt"
	"io/fs"
	"log"
	"net"
	"net/http"
	"time"

	"github.com/coder/websocket"

	"zerolink/secure"
)

// The page for phones without the Android app. It speaks the same encrypted protocol, over a WebSocket.
//
//go:embed web
var webFiles embed.FS

type webConn struct {
	c    *websocket.Conn
	idle time.Duration
}

func (w *webConn) Kind() string { return "web" }

func (w *webConn) ReadMsg() ([]byte, error) {
	ctx, cancel := context.WithTimeout(context.Background(), w.idle)
	defer cancel()
	_, b, err := w.c.Read(ctx)
	return b, err
}

func (w *webConn) WriteMsg(b []byte) error {
	ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
	defer cancel()
	return w.c.Write(ctx, websocket.MessageBinary, b)
}

func (w *webConn) Close() error { return w.c.CloseNow() }

func (s *server) webHandler() http.Handler {
	files, _ := fs.Sub(webFiles, "web")
	static := http.FileServerFS(files)
	slots := make(chan struct{}, 8)
	m := http.NewServeMux()
	m.HandleFunc("GET /", func(w http.ResponseWriter, r *http.Request) {
		h := w.Header()
		h.Set("Content-Security-Policy", "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' https:; "+
			"connect-src 'self' ws: https://cardputer.cc https://api.github.com; base-uri 'none'; form-action 'none'; frame-ancestors 'none'")
		h.Set("X-Content-Type-Options", "nosniff")
		h.Set("Referrer-Policy", "no-referrer")
		h.Set("Cache-Control", "no-store") // an update of the package must not meet an old page
		static.ServeHTTP(w, r)
	})
	m.HandleFunc("GET /ws", func(w http.ResponseWriter, r *http.Request) {
		select {
		case slots <- struct{}{}:
			defer func() { <-slots }()
		default:
			http.Error(w, "Too many connections.", http.StatusServiceUnavailable)
			return
		}
		c, err := websocket.Accept(w, r, nil) // only from this page: it compares Origin with Host
		if err != nil {
			return
		}
		c.SetReadLimit(secure.MaxTCP)
		s.serve(&webConn{c, 90 * time.Second}, nil)
	})
	return m
}

// listenWeb starts the page. The Android app does not need it, so a failure only leaves the page out.
func (s *server) listenWeb(port int) {
	l, err := net.Listen("tcp", fmt.Sprintf(":%d", port))
	if err != nil {
		log.Printf("web page: %v", err)
		return
	}
	s.webPort = l.Addr().(*net.TCPAddr).Port
	srv := &http.Server{Handler: s.webHandler(), ReadHeaderTimeout: 10 * time.Second, IdleTimeout: 30 * time.Second, MaxHeaderBytes: 16 << 10,
		ErrorLog: log.New(noLog{}, "", 0)}
	go srv.Serve(l)
}

// noLog drops the messages about browsers that try https first.
type noLog struct{}

func (noLog) Write(b []byte) (int, error) { return len(b), nil }

// webLink is the pairing link for a browser, or empty when none could reach the device. The secret is
// behind the #, which a browser does not send, and is the one of the link for the Android app.
func (s *server) webLink() string {
	ip := s.sys.Status().IP
	if s.webPort == 0 || ip == "" {
		return ""
	}
	s.openPairing()
	s.mu.Lock()
	defer s.mu.Unlock()
	return fmt.Sprintf("http://%s:%d/#%s", ip, s.webPort, s.pairing)
}
