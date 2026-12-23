package sysx

import (
	"context"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestStalledDownloadEnds(t *testing.T) {
	hold := make(chan struct{})
	srv := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Length", "1000")
		w.Write([]byte("abc"))
		w.(http.Flusher).Flush()
		<-hold
	}))
	defer srv.Close()
	defer close(hold)
	old, oldStall := http.DefaultClient, stall
	defer func() { http.DefaultClient, stall = old, oldStall }()
	http.DefaultClient, stall = srv.Client(), 200*time.Millisecond
	done := make(chan error, 1)
	go func() {
		done <- Fetch(context.Background(), srv.URL, filepath.Join(t.TempDir(), "x"), "", func(int) {})
	}()
	select {
	case err := <-done:
		if err == nil || !strings.Contains(err.Error(), "no data") {
			t.Fatal(err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("the download still waits")
	}
}

func TestPasswordLastsForWaitingJobs(t *testing.T) {
	s := &sudoer{pw: "x", until: time.Now().Add(-time.Second)}
	s.keep(true)
	if s.cached() != "x" {
		t.Fatal("forgotten while a job waits")
	}
	s.keep(false)
	if s.cached() != "" {
		t.Fatal("kept after the last job")
	}
}

func TestDownloadErrorHidesTheAddress(t *testing.T) {
	err := Fetch(context.Background(), "https://127.0.0.1:1/a.deb?token=secret", filepath.Join(t.TempDir(), "x"), "", func(int) {})
	if err == nil || strings.Contains(err.Error(), "secret") {
		t.Fatal(err)
	}
}
