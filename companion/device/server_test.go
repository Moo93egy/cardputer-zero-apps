package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"github.com/coder/websocket"

	"zerolink/secure"
	"zerolink/sysx"
)

type phoneClient struct {
	t    *testing.T
	conn net.Conn
	ch   *secure.Channel
	id   int
	jobs []job
}

func start(t *testing.T) (*server, string) {
	t.Helper()
	dir := t.TempDir()
	st, err := openState(dir)
	if err != nil {
		t.Fatal(err)
	}
	reg := filepath.Join(dir, "registry.json")
	os.WriteFile(reg, []byte(`{"apps":[{"title":"Clock","version":"1.2","download":{"package":"clock","url":"https://x/clock.deb","sha256":"00"}},
		{"title":"cardterm","version":"0.0.1","download":{"package":"cardterm","url":"https://x/c.deb","sha256":"00"}}]}`), 0o600)
	s := newServer(st, sysx.NewMock(st.ID, "Test", "1", 1), &registry{url: reg}, dir)
	l, err := s.listen("127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { l.Close() })
	return s, l.Addr().String()
}

func dial(t *testing.T, addr, id string, key []byte) (*phoneClient, error) {
	return dialFor(t, addr, id, key, 5*time.Second)
}

func dialFor(t *testing.T, addr, id string, key []byte, idle time.Duration) (*phoneClient, error) {
	c, err := net.Dial("tcp", addr)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { c.Close() })
	ch, err := secure.Dial(secure.TCP(c, idle), id, key)
	return &phoneClient{t: t, conn: c, ch: ch}, err
}

func (p *phoneClient) call(m string, params any) (map[string]any, string) {
	p.t.Helper()
	p.id++
	b, _ := json.Marshal(map[string]any{"id": p.id, "m": m, "p": params})
	if err := p.ch.Send(append([]byte{0}, b...)); err != nil {
		p.t.Fatal(err)
	}
	for {
		b, err := p.ch.Recv()
		if err != nil {
			return nil, "closed"
		}
		var r struct {
			ID int
			R  map[string]any
			E  *sysx.Error
			P  job
		}
		if err := json.Unmarshal(b[1:], &r); err != nil {
			p.t.Fatal(err)
		}
		if r.ID == 0 {
			p.jobs = append(p.jobs, r.P)
			continue
		}
		if r.ID != p.id {
			p.t.Fatalf("answer to %d, want %d", r.ID, p.id)
		}
		if r.E != nil {
			return nil, r.E.Code
		}
		return r.R, ""
	}
}

func (p *phoneClient) ok(m string, params any) map[string]any {
	p.t.Helper()
	r, code := p.call(m, params)
	if code != "" {
		p.t.Fatalf("%s: %s", m, code)
	}
	return r
}

func (p *phoneClient) want(code, m string, params any) {
	p.t.Helper()
	if _, got := p.call(m, params); got != code {
		p.t.Fatalf("%s: got error %q, want %q", m, got, code)
	}
}

func (p *phoneClient) upload(kind, name string, data []byte, sudo string) (map[string]any, string) {
	p.t.Helper()
	up := p.ok("upload.begin", map[string]any{"name": name, "size": len(data), "kind": kind})["upload"].(float64)
	for i := 0; i < len(data); i += 60000 {
		b := binary.BigEndian.AppendUint32([]byte{1}, uint32(up))
		p.ch.Send(append(b, data[i:min(i+60000, len(data))]...))
	}
	sum := sha256.Sum256(data)
	return p.call("upload.end", map[string]any{"upload": up, "sha256": hex.EncodeToString(sum[:]), "sudo": sudo})
}

func pairPhone(t *testing.T, s *server, addr string) *phoneClient {
	t.Helper()
	u, err := url.Parse(s.openPairing())
	if err != nil {
		t.Fatal(err)
	}
	secret, _ := secure.B64.DecodeString(u.Query().Get("s"))
	c, err := dial(t, addr, "pair", secret)
	if err != nil {
		t.Fatal(err)
	}
	c.want("bad_request", "status", nil)
	r := c.ok("pair", map[string]any{"name": "Pixel"})
	key, _ := secure.B64.DecodeString(r["key"].(string))
	if again, err := dial(t, addr, "pair", secret); err == nil {
		again.want("failed", "pair", nil)
	}
	p, err := dial(t, addr, r["phone"].(string), key)
	if err != nil {
		t.Fatal(err)
	}
	return p
}

func TestPairAndUse(t *testing.T) {
	s, addr := start(t)
	p := pairPhone(t, s, addr)
	if st := p.ok("status", nil); st["name"] != "Test" || st["battery"].(float64) != 82 {
		t.Fatal(st)
	}
	p.want("wrong_wifi_password", "wifi.connect", map[string]any{"ssid": "Workshop", "psk": "nope"})
	p.ok("wifi.connect", map[string]any{"ssid": "Workshop", "psk": "password"})
	p.want("not_found", "apps.install", map[string]any{"pkg": "nothing"})
	p.want("need_password", "apps.install", map[string]any{"pkg": "clock"})
	p.want("wrong_password", "apps.install", map[string]any{"pkg": "clock", "sudo": "x"})
	p.ok("apps.install", map[string]any{"pkg": "clock", "sudo": "zero"})
	for i := 0; ; i++ {
		time.Sleep(200 * time.Millisecond)
		js := p.ok("jobs", nil)["jobs"].([]any)
		if js[len(js)-1].(map[string]any)["state"] == "done" {
			break
		}
		if i > 50 {
			t.Fatal("install did not finish", js)
		}
	}
	if len(p.jobs) < 5 || p.jobs[len(p.jobs)-1].State != "done" {
		t.Fatalf("job events: %+v", p.jobs)
	}
	found := false
	for _, a := range p.ok("apps.list", nil)["apps"].([]any) {
		m := a.(map[string]any)
		found = found || m["pkg"] == "clock" && m["version"] == "1.2" && m["removable"] == true
		if m["pkg"] == "zerolink" && m["removable"] == true {
			t.Fatal("zerolink must not remove itself")
		}
	}
	if !found {
		t.Fatal("clock is not listed")
	}
	p.want("unsupported", "apps.remove", map[string]any{"pkg": "zerolink"})
}

func TestUploads(t *testing.T) {
	s, addr := start(t)
	p := pairPhone(t, s, addr)
	data := bytes.Repeat([]byte("zero"), 100000)
	r, code := p.upload("file", "../../.evil name?.txt", data, "")
	if code != "" || filepath.Dir(r["path"].(string)) != filepath.Join(s.home, "Downloads") {
		t.Fatal(r, code)
	}
	if got, _ := os.ReadFile(r["path"].(string)); !bytes.Equal(got, data) {
		t.Fatal("content differs")
	}
	r2, _ := p.upload("file", "../../.evil name?.txt", data, "")
	if r2["path"] == r["path"] {
		t.Fatal("overwrote a file")
	}
	if _, code := p.upload("deb", "x.deb", []byte("junk"), ""); code != "need_password" {
		t.Fatal(code)
	}
	if _, code := p.upload("deb", "x.deb", []byte("junk"), "zero"); code != "bad_request" {
		t.Fatal(code)
	}
	if left, _ := filepath.Glob(filepath.Join(s.st.dir, "staging", "*")); len(left) > 1 {
		t.Fatal("staging was not cleaned", left)
	}
}

func TestStrangersAreRefused(t *testing.T) {
	s, addr := start(t)
	if _, err := dial(t, addr, "pair", secure.Random(16)); err == nil {
		t.Fatal("pairing is closed, yet a phone got in")
	}
	s.openPairing()
	c, err := dial(t, addr, "pair", secure.Random(16))
	if err == nil {
		c.want("closed", "pair", map[string]any{"name": "Mallory"})
	}
	if len(s.st.phones()) != 0 {
		t.Fatal("paired with a wrong secret")
	}
	p := pairPhone(t, s, addr)
	id := s.st.phones()[0].ID
	key := s.st.key(id)
	p.ok("phones.remove", map[string]any{"phone": id})
	time.Sleep(500 * time.Millisecond)
	p.want("closed", "status", nil)
	if _, err := dial(t, addr, id, key); err == nil {
		t.Fatal("a removed phone got in")
	}
	if b, _ := os.Stat(filepath.Join(s.st.dir, "state.json")); b.Mode().Perm() != 0o600 {
		t.Fatal("state.json is readable by others")
	}
}

func TestFragments(t *testing.T) {
	for _, n := range []int{0, 1, 18, 19, 20, 38, 5000} {
		msg := secure.Random(n)
		var j secure.Joiner
		var got []byte
		parts := secure.Split(msg, 20)
		for i, f := range parts {
			if len(f) > 20 {
				t.Fatal("fragment too long")
			}
			m, err := j.Add(f)
			if err != nil || (m != nil) != (i == len(parts)-1) && n > 0 {
				t.Fatal(n, i, err)
			}
			got = m
		}
		if !bytes.Equal(got, msg) {
			t.Fatal(n)
		}
	}
}

// An install that is asked for while the same app is being removed must run after it.
func TestInstallDuringRemoval(t *testing.T) {
	s, addr := start(t)
	p := pairPhone(t, s, addr)
	ask := func(m string) job {
		t.Helper()
		b, _ := json.Marshal(p.ok(m, map[string]any{"pkg": "cardterm", "sudo": "zero"})["job"])
		var j job
		json.Unmarshal(b, &j)
		return j
	}
	remove := ask("apps.remove")
	install := ask("apps.install")
	if install.Kind != "install" || install.ID == remove.ID {
		t.Fatalf("the phone waits for %+v", install)
	}
	if again := ask("apps.install"); again.ID != install.ID {
		t.Fatal("the same install is queued twice")
	}
}

func TestFetchFromALink(t *testing.T) {
	s, addr := start(t)
	p := pairPhone(t, s, addr)
	p.want("bad_request", "apps.fetch", map[string]any{"url": "http://x/a.deb", "name": "a", "sudo": "zero"})
	p.want("bad_request", "apps.fetch", map[string]any{"url": "https://x/a.deb", "pkg": "--root", "sudo": "zero"})
	p.want("bad_request", "apps.fetch", map[string]any{"url": "https://x/a.deb", "token": "key", "sudo": "zero"})
	p.want("need_password", "apps.fetch", map[string]any{"url": "https://x/a.deb", "name": "a"})
	p.ok("apps.fetch", map[string]any{"url": "https://x/a.deb", "name": "a.deb", "sudo": "zero"})
	for end := time.Now().Add(10 * time.Second); s.listJobs()[0].State != "done"; time.Sleep(50 * time.Millisecond) {
		if time.Now().After(end) {
			t.Fatal(s.listJobs())
		}
	}
	for _, a := range p.ok("apps.list", nil)["apps"].([]any) {
		if m := a.(map[string]any); m["pkg"] == "demo-app" && m["removable"] == true {
			return
		}
	}
	t.Fatal("the app is not listed as removable")
}

func TestDetails(t *testing.T) {
	s, addr := start(t)
	p := pairPhone(t, s, addr)
	if d := p.ok("details", nil); d["packages"].(float64) < 1 || len(d["top"].([]any)) == 0 {
		t.Fatal(d)
	}
}

func ended(s *server) bool {
	select {
	case <-s.done:
		return true
	case <-time.After(300 * time.Millisecond):
		return false
	}
}

func TestCloseFinishesTheRunningInstall(t *testing.T) {
	s, addr := start(t)
	p := pairPhone(t, s, addr)
	p.ok("apps.fetch", map[string]any{"url": "https://x/a.deb", "name": "a.deb", "sudo": "zero"})
	for s.listJobs()[0].State == "queued" {
		time.Sleep(5 * time.Millisecond)
	}
	p.ok("apps.fetch", map[string]any{"url": "https://x/b.deb", "name": "b.deb"})
	s.close(true)
	if _, err := os.Stat(filepath.Join(s.st.dir, offFile)); err != nil {
		t.Fatal(err)
	}
	p.want("busy", "apps.fetch", map[string]any{"url": "https://x/c.deb", "name": "c.deb"})
	select {
	case <-s.done:
	case <-time.After(20 * time.Second):
		t.Fatal("still running")
	}
	if l := s.listJobs(); l[0].State != "done" || l[1].State != "failed" {
		t.Fatal(l)
	}
}

func TestOpenTakesACloseBack(t *testing.T) {
	s, _ := start(t)
	s.mu.Lock()
	s.jobs = append(s.jobs, &job{State: "installing"})
	s.mu.Unlock()
	s.close(true)
	s.open()
	s.mu.Lock()
	s.jobs[0].State = "done"
	s.mu.Unlock()
	s.endIfIdle()
	if ended(s) {
		t.Fatal("ended although it was opened again")
	}
	if _, err := os.Stat(filepath.Join(s.st.dir, offFile)); err == nil {
		t.Fatal("would stay off")
	}
	s.close(false)
	if !ended(s) {
		t.Fatal("did not end")
	}
}

func TestWebPage(t *testing.T) {
	s, _ := start(t)
	web := httptest.NewServer(s.webHandler())
	t.Cleanup(web.Close)
	res, err := http.Get(web.URL + "/")
	if err != nil || res.StatusCode != 200 || !strings.Contains(res.Header.Get("Content-Security-Policy"), "script-src 'self'") {
		t.Fatal("page:", err, res)
	}
	res.Body.Close()
	open := func(id string, key []byte) (*phoneClient, error) {
		c, _, err := websocket.Dial(t.Context(), web.URL+"/ws", nil)
		if err != nil {
			t.Fatal(err)
		}
		t.Cleanup(func() { c.CloseNow() })
		c.SetReadLimit(secure.MaxTCP)
		ch, err := secure.Dial(&webConn{c, 5 * time.Second}, id, key)
		return &phoneClient{t: t, ch: ch}, err
	}

	if s.webLink() != "" {
		t.Fatal("a link without the page")
	}
	s.webPort = 8638
	link := s.webLink()
	head, code, _ := strings.Cut(link, "/#")
	if head != "http://"+s.sys.Status().IP+":8638" {
		t.Fatal(link)
	}
	if !strings.Contains(s.openPairing(), "s="+code) {
		t.Fatal("the codes for the app and the browser differ")
	}
	secret, _ := secure.B64.DecodeString(code)
	if _, err := open("pair", secure.Random(16)); err == nil {
		// The handshake cannot tell, but nothing may be answered.
		p, _ := open("pair", secure.Random(16))
		p.ch.Send([]byte(`0{"id":1,"m":"pair"}`))
		if _, err := p.ch.Recv(); err == nil {
			t.Fatal("a wrong code was accepted")
		}
	}
	p, err := open("pair", secret)
	if err != nil {
		t.Fatal(err)
	}
	p.want("bad_request", "status", nil)
	r := p.ok("pair", map[string]any{"name": "iPhone"})
	if _, err := open("pair", secret); err == nil {
		t.Fatal("the code worked twice")
	}
	key, _ := secure.B64.DecodeString(r["key"].(string))
	if p, err = open(r["phone"].(string), key); err != nil {
		t.Fatal(err)
	}
	if list := p.ok("store", nil)["apps"].([]any); len(list) != 2 {
		t.Fatal("store:", list)
	}
	if _, code := p.upload("file", "a.txt", []byte("hello"), ""); code != "" {
		t.Fatal("upload:", code)
	}

	// Another site's page in the same browser must not reach the device.
	if _, _, err := websocket.Dial(t.Context(), web.URL+"/ws", &websocket.DialOptions{HTTPHeader: http.Header{"Origin": {"http://evil.example"}}}); err == nil {
		t.Fatal("another origin was accepted")
	}
}
