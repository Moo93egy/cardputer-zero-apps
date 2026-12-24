package main

import (
	"context"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"hash"
	"log"
	"net"
	"net/url"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode"

	"zerolink/secure"
	"zerolink/sysx"
)

const (
	pairFor   = 10 * time.Minute
	maxUpload = 2 << 30
	maxPhones = 16
)

type job struct {
	ID      int    `json:"id"`
	Kind    string `json:"kind"`
	Pkg     string `json:"pkg"`
	Title   string `json:"title"`
	State   string `json:"state"`
	Percent int    `json:"percent"`
	Error   string `json:"error"`
	run     func(j *job) error
}

type server struct {
	st   *state
	sys  sysx.System
	reg  *registry
	home string

	webPort int // of the page for other phones, 0 if there is none

	mu       sync.Mutex
	pairing  string // secret of the QR code on the screen
	pairEnd  time.Time
	pairedTo string
	jobs     []*job
	nextJob  int // starts at the time, so a restart does not use a number twice
	queue    chan *job
	sessions map[*session]bool
	closing  bool
	done     chan struct{} // gets one when the service should end
}

func newServer(st *state, sys sysx.System, reg *registry, home string) *server {
	s := &server{st: st, sys: sys, reg: reg, home: home, nextJob: int(time.Now().Unix()), queue: make(chan *job, 32), sessions: map[*session]bool{}, done: make(chan struct{}, 1)}
	go s.work()
	return s
}

// ---- on and off, from the device's own screen ----

// offFile keeps the service from starting with the device (see serve).
const offFile = "off"

// close ends the service, and it stays off until the app is opened again. A running install is finished first.
func (s *server) close(remember bool) {
	if remember {
		os.WriteFile(filepath.Join(s.st.dir, offFile), nil, 0o600)
	}
	s.mu.Lock()
	s.closing = true
	s.mu.Unlock()
	s.endIfIdle()
}

// open takes a close back that still waits for an install.
func (s *server) open() {
	os.Remove(filepath.Join(s.st.dir, offFile))
	s.mu.Lock()
	s.closing = false
	s.mu.Unlock()
}

func (s *server) endIfIdle() {
	s.mu.Lock()
	defer s.mu.Unlock()
	if !s.closing {
		return
	}
	for _, j := range s.jobs {
		if j.State != "done" && j.State != "failed" {
			return
		}
	}
	select {
	case s.done <- struct{}{}:
	default:
	}
}

// ---- pairing window, opened from the device's own screen ----

func (s *server) openPairing() string {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.pairing == "" || time.Now().After(s.pairEnd) {
		s.pairing = secure.B64.EncodeToString(secure.Random(16))
		s.pairEnd = time.Now().Add(pairFor)
	}
	s.pairedTo = ""
	st := s.sys.Status()
	q := url.Values{"v": {"1"}, "i": {st.ID}, "n": {st.Name}, "s": {s.pairing}, "h": {st.IP}, "p": {strconv.Itoa(st.Port)}}
	return "zerolink://pair?" + q.Encode()
}

func (s *server) closePairing() {
	s.mu.Lock()
	s.pairing = ""
	s.mu.Unlock()
}

func (s *server) lookup(id string) []byte {
	if id != "pair" {
		return s.st.key(id)
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.pairing == "" || time.Now().After(s.pairEnd) {
		return nil
	}
	k, _ := secure.B64.DecodeString(s.pairing)
	return k
}

// ---- sessions ----

type upload struct {
	name, kind string
	size, got  int64
	f          *os.File
	sum        hash.Hash
	touched    time.Time
}

type session struct {
	s       *server
	ch      *secure.Channel
	uploads map[uint32]*upload
	nextUp  uint32
	slots   chan struct{}
}

func (s *server) listen(addr string) (net.Listener, error) {
	l, err := net.Listen("tcp", addr)
	if err != nil {
		return nil, err
	}
	slots := make(chan struct{}, 16)
	go func() {
		for {
			c, err := l.Accept()
			if err != nil {
				if errors.Is(err, net.ErrClosed) {
					return
				}
				time.Sleep(200 * time.Millisecond)
				continue
			}
			select {
			case slots <- struct{}{}:
				go func() {
					defer func() { <-slots }()
					s.serve(secure.TCP(c, 90*time.Second), c)
				}()
			default:
				c.Close()
			}
		}
	}()
	return l, nil
}

// serve runs one phone connection until it ends. raw is nil for Bluetooth.
func (s *server) serve(c secure.Conn, raw net.Conn) {
	defer c.Close()
	timer := time.AfterFunc(15*time.Second, func() { c.Close() })
	ch, err := secure.Accept(c, s.lookup)
	if err != nil {
		timer.Stop()
		if errors.Is(err, secure.ErrUnknownKey) {
			log.Printf("%s: refused an unknown phone", c.Kind())
		}
		return
	}
	ss := &session{s: s, ch: ch, uploads: map[uint32]*upload{}, slots: make(chan struct{}, 8)}
	first := true
	defer func() {
		timer.Stop()
		freeSoon()
		s.mu.Lock()
		delete(s.sessions, ss)
		s.mu.Unlock()
		for id := range ss.uploads {
			ss.dropUpload(id)
		}
	}()
	for {
		b, err := ch.Recv()
		if err != nil {
			return
		}
		if first {
			// Only now is the phone known to hold the key.
			first = false
			timer.Stop()
			if ch.KeyID != "pair" {
				s.mu.Lock()
				s.sessions[ss] = true
				s.mu.Unlock()
			}
		}
		if len(b) == 0 {
			return
		}
		switch b[0] {
		case 1:
			if ch.KeyID == "pair" || ss.chunk(b[1:]) != nil {
				return
			}
		case 0:
			var r request
			if json.Unmarshal(b[1:], &r) != nil {
				return
			}
			if strings.HasPrefix(r.M, "upload.") || r.M == "pair" {
				ss.answer(r) // in order with the chunks
				continue
			}
			ss.slots <- struct{}{}
			go func() {
				defer func() { <-ss.slots }()
				ss.answer(r)
			}()
		default:
			return
		}
	}
}

type request struct {
	ID int             `json:"id"`
	M  string          `json:"m"`
	P  json.RawMessage `json:"p"`
}

func (ss *session) send(v any) {
	b, err := json.Marshal(v)
	if err != nil {
		log.Printf("answer: %v", err)
		return
	}
	if ss.ch.Send(append([]byte{0}, b...)) != nil {
		ss.ch.Close()
	}
}

func (ss *session) answer(r request) {
	res, err := ss.call(r)
	if err != nil {
		var e *sysx.Error
		if !errors.As(err, &e) {
			log.Printf("%s: %v", r.M, err)
			e = sysx.Errf("failed", "%v", err)
		}
		ss.send(map[string]any{"id": r.ID, "e": e})
		return
	}
	if res == nil {
		res = map[string]any{}
	}
	ss.send(map[string]any{"id": r.ID, "r": res})
}

type params struct {
	Name, URL            string
	SSID, PSK, Sudo, Pkg string
	Kind, SHA256         string
	Action, Phone, Token string
	Hidden, Cached       bool
	Size                 int64
	Upload               uint32
}

func clean(s string, n int) string {
	s = strings.TrimSpace(strings.Map(func(r rune) rune {
		if unicode.IsControl(r) {
			return ' '
		}
		return r
	}, strings.ToValidUTF8(s, "")))
	if r := []rune(s); len(r) > n {
		s = string(r[:n])
	}
	return s
}

func (ss *session) call(r request) (any, error) {
	s := ss.s
	var p params
	if len(r.P) > 0 {
		if err := json.Unmarshal(r.P, &p); err != nil {
			return nil, sysx.Errf("bad_request", "%v", err)
		}
	}
	ctx, cancel := context.WithTimeout(context.Background(), 2*time.Minute)
	defer cancel()
	if ss.ch.KeyID == "pair" {
		if r.M != "pair" {
			return nil, sysx.Errf("bad_request", "Pair first.")
		}
		return ss.pair(clean(p.Name, 40))
	}
	switch r.M {
	case "status":
		return s.sys.Status(), nil
	case "details":
		return s.sys.Details(), nil
	case "wifi.scan":
		n, err := s.sys.ScanWifi(ctx, p.Sudo, p.Cached)
		return map[string]any{"networks": n}, err
	case "wifi.connect":
		if p.SSID == "" || len(p.SSID) > 32 {
			return nil, sysx.Errf("bad_request", "A network name has 1 to 32 bytes.")
		}
		if err := s.sys.ConnectWifi(ctx, p.SSID, p.PSK, p.Hidden, p.Sudo); err != nil {
			return nil, err
		}
		ip := ""
		for i := 0; i < 20 && ip == ""; i++ {
			if ip = sysx.LocalIP(); ip == "" {
				time.Sleep(250 * time.Millisecond)
			}
		}
		return map[string]any{"ssid": p.SSID, "ip": ip}, nil
	case "apps.list":
		apps, err := s.apps(ctx)
		return map[string]any{"apps": apps}, err
	case "store":
		list, err := s.catalogue(ctx)
		return map[string]any{"apps": list}, err
	case "apps.install":
		return s.install(ctx, p.Pkg, p.Sudo)
	case "apps.fetch":
		return s.fetch(ctx, p)
	case "apps.remove":
		return s.remove(ctx, p.Pkg, p.Sudo)
	case "jobs":
		return map[string]any{"jobs": s.listJobs()}, nil
	case "upload.begin":
		return ss.beginUpload(p)
	case "upload.end":
		return ss.endUpload(ctx, p)
	case "upload.cancel":
		ss.dropUpload(p.Upload)
		return nil, nil
	case "power":
		if p.Action != "reboot" && p.Action != "poweroff" {
			return nil, sysx.Errf("bad_request", "Unknown action.")
		}
		if err := s.sys.CheckRoot(ctx, p.Sudo); err != nil {
			return nil, err
		}
		return nil, s.sys.Power(ctx, p.Action)
	case "phones":
		list := []map[string]any{}
		for _, ph := range s.st.phones() {
			list = append(list, map[string]any{"id": ph.ID, "name": ph.Name, "added": ph.Added, "self": ph.ID == ss.ch.KeyID})
		}
		return map[string]any{"phones": list}, nil
	case "phones.remove":
		return nil, s.removePhone(p.Phone)
	}
	return nil, sysx.Errf("unsupported", "This version of ZeroLink on the device does not know %q.", r.M)
}

func (ss *session) pair(name string) (any, error) {
	s := ss.s
	if name == "" {
		name = "Android phone"
	}
	if len(s.st.phones()) >= maxPhones {
		return nil, sysx.Errf("failed", "Too many phones are paired. Remove one on the device first.")
	}
	s.mu.Lock()
	ok := s.pairing != ""
	s.pairing = "" // one phone for each QR code
	if ok {
		s.pairedTo = name
	}
	s.mu.Unlock()
	if !ok {
		return nil, sysx.Errf("failed", "This QR code was already used. Scan the new one.")
	}
	p := s.st.addPhone(name)
	log.Printf("paired with %q over %s", name, ss.ch.Kind())
	st := s.sys.Status()
	return map[string]any{"phone": p.ID, "key": p.Key, "device": st.ID, "name": st.Name}, nil
}

func (s *server) removePhone(id string) error {
	found := false
	err := s.st.change(func() {
		keep := s.st.Phones[:0]
		for _, p := range s.st.Phones {
			if p.ID == id {
				found = true
			} else {
				keep = append(keep, p)
			}
		}
		s.st.Phones = keep
	})
	if !found {
		return sysx.Errf("not_found", "This phone is not paired.")
	}
	// Let the answer go out, then end the phone's open connections.
	time.AfterFunc(300*time.Millisecond, func() {
		s.mu.Lock()
		defer s.mu.Unlock()
		for ss := range s.sessions {
			if ss.ch.KeyID == id {
				go ss.ch.Close()
			}
		}
	})
	return err
}

// ---- jobs: one install or removal at a time ----

func (s *server) publish(j *job, change func()) {
	s.mu.Lock()
	change()
	ev := map[string]any{"ev": "job", "p": *j}
	list := make([]*session, 0, len(s.sessions))
	for ss := range s.sessions {
		list = append(list, ss)
	}
	s.mu.Unlock()
	for _, ss := range list {
		ss.send(ev)
	}
}

func (s *server) add(j *job) (any, error) {
	s.mu.Lock()
	if s.closing {
		s.mu.Unlock()
		return nil, sysx.Errf("busy", "ZeroLink is being closed on the device.")
	}
	var last *job // of this app, and not finished
	for _, o := range s.jobs {
		if j.Pkg != "" && o.Pkg == j.Pkg && o.State != "done" && o.State != "failed" {
			last = o
		}
	}
	if last != nil && last.Kind == j.Kind {
		copy := *last
		s.mu.Unlock()
		return map[string]any{"job": copy}, nil
	}
	s.nextJob++
	j.ID, j.State = s.nextJob, "queued"
	s.jobs = append(s.jobs, j)
	if len(s.jobs) > 50 { // more than the queue holds, so no waiting job is forgotten
		s.jobs = s.jobs[len(s.jobs)-50:]
	}
	copy := *j
	s.mu.Unlock()
	s.sys.KeepRoot(true)
	select {
	case s.queue <- j:
		return map[string]any{"job": copy}, nil
	default:
		s.sys.KeepRoot(false)
		s.publish(j, func() { j.State, j.Error = "failed", "Too many installs are waiting." })
		return nil, sysx.Errf("busy", "Too many installs are waiting.")
	}
}

func (s *server) work() {
	for j := range s.queue {
		s.mu.Lock()
		closing := s.closing
		s.mu.Unlock()
		var err error
		if closing {
			err = sysx.Errf("failed", "ZeroLink was closed on the device.")
		} else {
			log.Printf("%s %s: started", j.Kind, j.Pkg)
			err = j.run(j)
		}
		s.sys.KeepRoot(false)
		s.publish(j, func() {
			j.State, j.Percent = "done", 100
			if err != nil {
				j.State, j.Error = "failed", err.Error()
				var e *sysx.Error
				if errors.As(err, &e) {
					j.Error = e.Msg
				}
				log.Printf("%s %s: %v", j.Kind, j.Pkg, err)
			}
		})
		s.endIfIdle()
	}
}

func (s *server) listJobs() []job {
	s.mu.Lock()
	defer s.mu.Unlock()
	out := []job{}
	for _, j := range s.jobs {
		out = append(out, *j)
	}
	return out
}

func (s *server) apps(ctx context.Context) ([]sysx.App, error) {
	apps, err := s.sys.Apps()
	if err != nil {
		return nil, err
	}
	// Offline the catalogue may be missing: then only apps installed from a file can be removed.
	reg, _ := s.reg.get(ctx, false)
	for i := range apps {
		_, known := reg[apps[i].Pkg]
		apps[i].Removable = apps[i].Pkg != "zerolink" && (known || s.st.isLocal(apps[i].Pkg))
		if known && apps[i].Title == apps[i].Pkg {
			apps[i].Title = reg[apps[i].Pkg].Title
		}
	}
	sort.Slice(apps, func(i, j int) bool { return strings.ToLower(apps[i].Title) < strings.ToLower(apps[j].Title) })
	return apps, nil
}

type storeApp struct {
	Pkg     string `json:"pkg"`
	Title   string `json:"title"`
	Version string `json:"version"`
	Summary string `json:"summary"`
	Icon    string `json:"icon"`
}

// catalogue is the store for the web page. The Android app reads it by itself, with pictures and languages.
func (s *server) catalogue(ctx context.Context) ([]storeApp, error) {
	reg, err := s.reg.get(ctx, true)
	if err != nil {
		return nil, err
	}
	list := make([]storeApp, 0, len(reg))
	for pkg, e := range reg {
		list = append(list, storeApp{pkg, e.Title, e.Version, clean(e.Summary, 160), e.Icon})
	}
	sort.Slice(list, func(i, j int) bool { return strings.ToLower(list[i].Title) < strings.ToLower(list[j].Title) })
	return list, nil
}

func (s *server) installed(pkg, version string) {
	if m, ok := s.sys.(*sysx.Mock); ok {
		m.Installed(pkg, version)
	}
}

func (s *server) install(ctx context.Context, pkg, sudo string) (any, error) {
	reg, err := s.reg.get(ctx, true)
	if err != nil {
		return nil, err
	}
	e, ok := reg[pkg]
	if !ok {
		return nil, sysx.Errf("not_found", "This app is not in the store catalogue.")
	}
	if err := s.sys.CheckRoot(ctx, sudo); err != nil {
		return nil, err
	}
	return s.add(&job{Kind: "install", Pkg: pkg, Title: e.Title, run: func(j *job) error {
		ctx, cancel := context.WithTimeout(context.Background(), 40*time.Minute)
		defer cancel()
		path := filepath.Join(s.st.dir, "staging", fmt.Sprintf("job%d.deb", j.ID))
		defer os.Remove(path)
		s.publish(j, func() { j.State = "downloading" })
		if err := s.sys.Download(ctx, e.Download.URL, "", path, e.Download.SHA256, func(p int) {
			s.publish(j, func() { j.Percent = p })
		}); err != nil {
			return err
		}
		s.publish(j, func() { j.State, j.Percent = "installing", 100 })
		if err := s.sys.InstallDeb(ctx, path); err != nil {
			return err
		}
		s.installed(pkg, e.Version)
		return nil
	}})
}

// fetch installs a .deb from any https address, such as a GitHub repository.
func (s *server) fetch(ctx context.Context, p params) (any, error) {
	if !strings.HasPrefix(p.URL, "https://") || len(p.URL) > 8<<10 {
		return nil, sysx.Errf("bad_request", "This is not a secure download link.")
	}
	if p.Token != "" && (!strings.HasPrefix(p.URL, "https://api.github.com/") || strings.ContainsFunc(p.Token, unicode.IsControl)) {
		return nil, sysx.Errf("bad_request", "A token is only for GitHub.")
	}
	if p.Pkg != "" && !sysx.PkgName.MatchString(p.Pkg) {
		return nil, sysx.Errf("bad_request", "This is not a package name.")
	}
	if free := s.sys.Status().DiskFree; free > 0 && p.Size > free/2 {
		return nil, sysx.Errf("failed", "Not enough free space on the device.")
	}
	if err := s.sys.CheckRoot(ctx, p.Sudo); err != nil {
		return nil, err
	}
	return s.add(&job{Kind: "install", Pkg: p.Pkg, Title: clean(p.Name, 80), run: func(j *job) error {
		ctx, cancel := context.WithTimeout(context.Background(), 40*time.Minute)
		defer cancel()
		path := filepath.Join(s.st.dir, "staging", fmt.Sprintf("job%d.deb", j.ID))
		defer os.Remove(path)
		s.publish(j, func() { j.State = "downloading" })
		if err := s.sys.Download(ctx, p.URL, p.Token, path, p.SHA256, func(n int) {
			s.publish(j, func() { j.Percent = n })
		}); err != nil {
			return err
		}
		pkg, version, err := s.sys.DebInfo(path)
		if err != nil {
			return err
		}
		s.publish(j, func() { j.State, j.Percent, j.Pkg = "installing", 100, pkg })
		if err := s.sys.InstallDeb(ctx, path); err != nil {
			return err
		}
		s.installed(pkg, version)
		return s.st.addLocal(pkg)
	}})
}

func (s *server) remove(ctx context.Context, pkg, sudo string) (any, error) {
	apps, err := s.apps(ctx)
	if err != nil {
		return nil, err
	}
	for _, a := range apps {
		if a.Pkg != pkg {
			continue
		}
		if !a.Removable {
			return nil, sysx.Errf("unsupported", "%s is part of the system and cannot be removed here.", a.Title)
		}
		if err := s.sys.CheckRoot(ctx, sudo); err != nil {
			return nil, err
		}
		return s.add(&job{Kind: "remove", Pkg: pkg, Title: a.Title, run: func(j *job) error {
			ctx, cancel := context.WithTimeout(context.Background(), 10*time.Minute)
			defer cancel()
			s.publish(j, func() { j.State = "removing" })
			return s.sys.RemovePkg(ctx, pkg)
		}})
	}
	return nil, sysx.Errf("not_found", "This app is not installed.")
}

// ---- uploads ----

func (ss *session) beginUpload(p params) (any, error) {
	if ss.ch.Kind() == "ble" {
		return nil, sysx.Errf("needs_wifi", "Files need Wi-Fi. Bluetooth is too slow for them.")
	}
	limit := int64(maxUpload)
	switch p.Kind {
	case "file", "deb":
	default:
		return nil, sysx.Errf("bad_request", "Unknown kind of upload.")
	}
	if p.Size < 0 || p.Size > limit {
		return nil, sysx.Errf("bad_request", "This file is too large.")
	}
	if len(ss.uploads) >= 4 {
		return nil, sysx.Errf("busy", "Too many uploads at once.")
	}
	if free := ss.s.sys.Status().DiskFree; free > 0 && p.Size > free-(100<<20) {
		return nil, sysx.Errf("failed", "Not enough free space on the device.")
	}
	f, err := os.CreateTemp(filepath.Join(ss.s.st.dir, "staging"), "upload-*.part")
	if err != nil {
		return nil, err
	}
	ss.nextUp++
	ss.uploads[ss.nextUp] = &upload{name: safeName(p.Name), kind: p.Kind, size: p.Size, f: f, sum: sha256.New(), touched: time.Now()}
	return map[string]any{"upload": ss.nextUp}, nil
}

func (ss *session) chunk(b []byte) error {
	if len(b) < 4 {
		return errors.New("short chunk")
	}
	u := ss.uploads[binary.BigEndian.Uint32(b)]
	if u == nil {
		return nil // cancelled while chunks were on the way
	}
	b = b[4:]
	if u.got += int64(len(b)); u.got > u.size {
		return errors.New("upload is longer than announced")
	}
	u.sum.Write(b)
	_, err := u.f.Write(b)
	return err
}

func (ss *session) dropUpload(id uint32) {
	if u := ss.uploads[id]; u != nil {
		u.f.Close()
		os.Remove(u.f.Name())
		delete(ss.uploads, id)
	}
}

func (ss *session) endUpload(ctx context.Context, p params) (any, error) {
	s := ss.s
	u := ss.uploads[p.Upload]
	if u == nil {
		return nil, sysx.Errf("not_found", "Unknown upload.")
	}
	if u.got != u.size || hex.EncodeToString(u.sum.Sum(nil)) != strings.ToLower(p.SHA256) {
		ss.dropUpload(p.Upload)
		return nil, sysx.Errf("failed", "The file did not arrive complete. Try again.")
	}
	if u.kind == "deb" {
		// Keep the upload when the password is missing or wrong, so the phone can answer and retry.
		if err := s.sys.CheckRoot(ctx, p.Sudo); err != nil {
			return nil, err
		}
	}
	defer ss.dropUpload(p.Upload)
	if err := u.f.Close(); err != nil {
		return nil, err
	}
	tmp := u.f.Name()
	switch u.kind {
	case "file":
		dir := filepath.Join(s.home, "Downloads")
		if err := os.MkdirAll(dir, 0o755); err != nil {
			return nil, err
		}
		path, err := place(tmp, dir, u.name)
		if err != nil {
			return nil, err
		}
		return map[string]any{"path": path}, nil
	case "deb":
		pkg, version, err := s.sys.DebInfo(tmp)
		if err != nil {
			return nil, err
		}
		path := filepath.Join(s.st.dir, "staging", filepath.Base(tmp)+".deb")
		if err := os.Rename(tmp, path); err != nil {
			return nil, err
		}
		return s.add(&job{Kind: "install", Pkg: pkg, Title: pkg + " " + version, run: func(j *job) error {
			defer os.Remove(path)
			ctx, cancel := context.WithTimeout(context.Background(), 30*time.Minute)
			defer cancel()
			s.publish(j, func() { j.State, j.Percent = "installing", 100 })
			if err := s.sys.InstallDeb(ctx, path); err != nil {
				return err
			}
			s.installed(pkg, version)
			return s.st.addLocal(pkg)
		}})
	}
	return nil, sysx.Errf("bad_request", "Unknown kind of upload.")
}

func safeName(n string) string {
	n = clean(n, 120)
	n = strings.Map(func(r rune) rune {
		if strings.ContainsRune(`/\:*?"<>|`, r) {
			return '_'
		}
		return r
	}, n)
	n = strings.TrimLeft(n, ".- ")
	if len(n) > 200 {
		n = strings.ToValidUTF8(n[len(n)-200:], "")
	}
	if n == "" {
		return "file"
	}
	return n
}

// place moves tmp into dir without ever overwriting a file.
func place(tmp, dir, name string) (string, error) {
	ext := filepath.Ext(name)
	base := strings.TrimSuffix(name, ext)
	for i := 0; i < 1000; i++ {
		path := filepath.Join(dir, name)
		if i > 0 {
			path = filepath.Join(dir, fmt.Sprintf("%s (%d)%s", base, i, ext))
		}
		f, err := os.OpenFile(path, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o644)
		if errors.Is(err, os.ErrExist) {
			continue
		}
		if err != nil {
			return "", err
		}
		f.Close()
		if err := os.Rename(tmp, path); err != nil {
			// another file system
			if err := copyFile(tmp, path); err != nil {
				os.Remove(path)
				return "", err
			}
			return path, nil
		}
		return path, os.Chmod(path, 0o644)
	}
	return "", sysx.Errf("failed", "Too many files with this name.")
}
