// Package link connects the PC helper to the Zero app. The Zero listens and the PC connects, so the PC
// needs no open port. Everything runs over TLS with the Zero's own certificate, which the PC pins when
// it pairs. Messages are one JSON object per line.
package link

import (
	"bufio"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"crypto/tls"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/hex"
	"encoding/json"
	"encoding/pem"
	"errors"
	"fmt"
	"io"
	"math/big"
	"net"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"

	"zeronod/engine"
)

const (
	Port     = 8641
	maxLine  = 4 << 20
	alphabet = "ABCDEFGHJKMNPQRSTUVWXYZ23456789" // no letters that look alike
	ping     = 10 * time.Second
	silence  = 35 * time.Second
	ask      = "zeronod? "
	reply    = "zeronod! "
)

// greeting is the first message of the PC. Proof shows that it knows the pairing code, Token that it is paired.
type greeting struct {
	Name  string `json:"name"`
	ID    string `json:"id"`
	Nonce string `json:"nonce,omitempty"`
	Proof string `json:"proof,omitempty"`
	Token string `json:"token,omitempty"`
}

type welcome struct {
	Error string `json:"error,omitempty"`
	Name  string `json:"name,omitempty"`
	Proof string `json:"proof,omitempty"`
	Token string `json:"token,omitempty"`
}

func Random(n int) string {
	b := make([]byte, n)
	rand.Read(b)
	return hex.EncodeToString(b)
}

// NewCode makes a pairing code of 12 characters, which is about 59 bits.
func NewCode() string {
	var b strings.Builder
	for i := range 12 {
		if i > 0 && i%4 == 0 {
			b.WriteByte('-')
		}
		n, _ := rand.Int(rand.Reader, big.NewInt(int64(len(alphabet))))
		b.WriteByte(alphabet[n.Int64()])
	}
	return b.String()
}

func clean(code string) string {
	return strings.Map(func(r rune) rune {
		if strings.ContainsRune(alphabet, r) {
			return r
		}
		return -1
	}, strings.ToUpper(code))
}

// proof binds the code to the certificate that this side sees, so someone in between cannot pass it on.
func proof(code, side, fingerprint, nonce string) string {
	m := hmac.New(sha256.New, []byte(clean(code)))
	fmt.Fprintf(m, "%s|%s|%s", side, fingerprint, nonce)
	return hex.EncodeToString(m.Sum(nil))
}

func same(a, b string) bool { return subtle.ConstantTimeCompare([]byte(a), []byte(b)) == 1 }

func hash(token string) string {
	h := sha256.Sum256([]byte(token))
	return hex.EncodeToString(h[:])
}

func fingerprint(der []byte) string {
	h := sha256.Sum256(der)
	return hex.EncodeToString(h[:])
}

func certificate(path string) (tls.Certificate, error) {
	if b, err := os.ReadFile(path); err == nil {
		return tls.X509KeyPair(b, b)
	}
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return tls.Certificate{}, err
	}
	serial, _ := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 100))
	// The Zero has no battery clock, so its date can be wrong. The PC checks the fingerprint, not the dates.
	t := x509.Certificate{SerialNumber: serial, Subject: pkix.Name{CommonName: "ZeroNod"},
		NotBefore: time.Unix(0, 0), NotAfter: time.Date(2100, 1, 1, 0, 0, 0, 0, time.UTC)}
	der, err := x509.CreateCertificate(rand.Reader, &t, &t, &key.PublicKey, key)
	if err != nil {
		return tls.Certificate{}, err
	}
	k, err := x509.MarshalPKCS8PrivateKey(key)
	if err != nil {
		return tls.Certificate{}, err
	}
	b := append(pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: der}), pem.EncodeToMemory(&pem.Block{Type: "PRIVATE KEY", Bytes: k})...)
	if err := WriteFile(path, b); err != nil {
		return tls.Certificate{}, err
	}
	return tls.X509KeyPair(b, b)
}

// WriteFile replaces a private file in one step.
func WriteFile(path string, b []byte) error {
	if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
		return err
	}
	if err := os.WriteFile(path+".tmp", b, 0o600); err != nil {
		return err
	}
	return os.Rename(path+".tmp", path)
}

// lines sends and receives JSON lines, with a keep-alive so that a lost peer is noticed.
type lines struct {
	c  net.Conn
	r  *bufio.Reader
	mu sync.Mutex
}

func newLines(c net.Conn) *lines { return &lines{c: c, r: bufio.NewReaderSize(c, 64<<10)} }

func (l *lines) send(v any) error {
	b, err := json.Marshal(v)
	if err != nil {
		return err
	}
	return l.raw(append(b, '\n'))
}

func (l *lines) raw(b []byte) error {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.c.SetWriteDeadline(time.Now().Add(10 * time.Second))
	_, err := l.c.Write(b)
	return err
}

func (l *lines) recv(v any, limit int, wait time.Duration) error {
	for {
		l.c.SetReadDeadline(time.Now().Add(wait))
		var b []byte
		for {
			part, err := l.r.ReadSlice('\n')
			b = append(b, part...)
			if len(b) > limit {
				return errors.New("message too long")
			}
			if err == nil {
				break
			}
			if err != bufio.ErrBufferFull {
				return err
			}
		}
		if len(b) > 1 {
			return json.Unmarshal(b, v)
		}
	}
}

func (l *lines) keepAlive(done <-chan struct{}) {
	t := time.NewTicker(ping)
	defer t.Stop()
	for {
		select {
		case <-done:
			return
		case <-t.C:
			if l.raw([]byte("\n")) != nil {
				l.c.Close()
				return
			}
		}
	}
}

// PC is a paired computer, as the Zero stores it.
type PC struct {
	ID    string `json:"id"`
	Name  string `json:"name"`
	Token string `json:"token"` // sha256
}

// Server is the Zero's side.
type Server struct {
	Name  string
	Dir   string
	Event func(pc PC, ev engine.Event)
	State func(pc PC, up bool)

	mu    sync.Mutex
	pcs   []PC
	conns map[string]*lines
	code  string
	tries int
	fp    string
}

func (s *Server) file() string { return filepath.Join(s.Dir, "pcs.json") }

// Listen starts the server and returns once the port is open.
func (s *Server) Listen(ctx context.Context) error {
	s.conns = map[string]*lines{}
	if b, err := os.ReadFile(s.file()); err == nil {
		if err := json.Unmarshal(b, &s.pcs); err != nil {
			return fmt.Errorf("%s: %w", s.file(), err)
		}
	}
	cert, err := certificate(filepath.Join(s.Dir, "zero.pem"))
	if err != nil {
		return err
	}
	s.fp = fingerprint(cert.Certificate[0])
	l, err := net.Listen("tcp", fmt.Sprintf(":%d", Port))
	if err != nil {
		return err
	}
	context.AfterFunc(ctx, func() { l.Close() })
	go s.beacon(ctx)
	slots := make(chan struct{}, 16)
	go func() {
		for {
			c, err := l.Accept()
			if err != nil {
				if ctx.Err() != nil {
					return
				}
				time.Sleep(time.Second)
				continue
			}
			select {
			case slots <- struct{}{}:
				go func() {
					defer func() { <-slots }()
					s.serve(tls.Server(c, &tls.Config{Certificates: []tls.Certificate{cert}, MinVersion: tls.VersionTLS13}))
				}()
			default:
				c.Close()
			}
		}
	}()
	return nil
}

// beacon answers a PC that looks for its Zero after the address changed.
func (s *Server) beacon(ctx context.Context) {
	c, err := net.ListenPacket("udp4", fmt.Sprintf(":%d", Port))
	if err != nil {
		return
	}
	context.AfterFunc(ctx, func() { c.Close() })
	b := make([]byte, 200)
	for {
		n, from, err := c.ReadFrom(b)
		if err != nil {
			return
		}
		if string(b[:n]) == ask+s.fp[:16] {
			c.WriteTo([]byte(reply+s.fp[:16]), from)
		}
	}
}

func (s *Server) serve(c net.Conn) {
	defer c.Close()
	l := newLines(c)
	var g greeting
	if l.recv(&g, 4096, 10*time.Second) != nil || g.ID == "" || len(g.ID) > 64 {
		return
	}
	if r := []rune(strings.TrimSpace(g.Name)); len(r) > 40 {
		g.Name = string(r[:40])
	}
	if g.Proof != "" {
		l.send(s.pair(g))
		return
	}
	s.mu.Lock()
	var pc PC
	for _, p := range s.pcs {
		if p.ID == g.ID && same(p.Token, hash(g.Token)) {
			pc = p
		}
	}
	if pc.ID == "" {
		s.mu.Unlock()
		l.send(welcome{Error: "not paired"})
		return
	}
	if old := s.conns[pc.ID]; old != nil {
		old.c.Close()
	}
	s.conns[pc.ID] = l
	s.mu.Unlock()
	if l.send(welcome{Name: s.Name}) != nil {
		return
	}
	done := make(chan struct{})
	go l.keepAlive(done)
	s.State(pc, true)
	for {
		var ev engine.Event
		if err := l.recv(&ev, maxLine, silence); err != nil {
			break
		}
		s.Event(pc, ev)
	}
	close(done)
	s.mu.Lock()
	last := s.conns[pc.ID] == l
	if last {
		delete(s.conns, pc.ID)
	}
	s.mu.Unlock()
	if last {
		s.State(pc, false)
	}
}

// Code opens pairing and returns the code to show. Close ends it.
func (s *Server) Code() string {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.code, s.tries = NewCode(), 0
	return s.code
}

func (s *Server) CloseCode() {
	s.mu.Lock()
	s.code = ""
	s.mu.Unlock()
}

func (s *Server) pair(g greeting) welcome {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.code == "" {
		return welcome{Error: "open \"Connect a PC\" in ZeroNod on the Zero first"}
	}
	if !same(g.Proof, proof(s.code, "pc", s.fp, g.Nonce)) {
		if s.tries++; s.tries >= 5 {
			s.code = ""
			return welcome{Error: "too many wrong codes: open \"Connect a PC\" on the Zero again"}
		}
		return welcome{Error: "the code is wrong"}
	}
	token := Random(32)
	pcs := []PC{{ID: g.ID, Name: g.Name, Token: hash(token)}}
	for _, p := range s.pcs {
		if p.ID != g.ID {
			pcs = append(pcs, p)
		}
	}
	if err := s.save(pcs); err != nil {
		return welcome{Error: "the Zero could not save the pairing: " + err.Error()}
	}
	w := welcome{Name: s.Name, Token: token, Proof: proof(s.code, "zero", s.fp, g.Nonce)}
	s.code = ""
	return w
}

func (s *Server) save(pcs []PC) error {
	b, _ := json.Marshal(pcs)
	if err := WriteFile(s.file(), b); err != nil {
		return err
	}
	s.pcs = pcs
	return nil
}

func (s *Server) PCs() []PC {
	s.mu.Lock()
	defer s.mu.Unlock()
	return append([]PC{}, s.pcs...)
}

func (s *Server) Forget(id string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	var keep []PC
	for _, p := range s.pcs {
		if p.ID != id {
			keep = append(keep, p)
		}
	}
	if err := s.save(keep); err != nil {
		return err
	}
	if l := s.conns[id]; l != nil {
		l.c.Close()
	}
	return nil
}

func (s *Server) Send(id string, c engine.Command) error {
	s.mu.Lock()
	l := s.conns[id]
	s.mu.Unlock()
	if l == nil {
		return errors.New("the PC is not connected")
	}
	return l.send(c)
}

// Pairing is what the PC stores.
type Pairing struct {
	ID          string `json:"id"`
	Address     string `json:"address"`
	Fingerprint string `json:"fingerprint"`
	Token       string `json:"token"`
	Zero        string `json:"zero"`
}

func address(host string) string {
	if _, _, err := net.SplitHostPort(host); err == nil {
		return host
	}
	return net.JoinHostPort(host, fmt.Sprint(Port))
}

// dial connects and returns the fingerprint of the certificate that the other side has.
func dial(ctx context.Context, addr string) (*lines, string, error) {
	d := tls.Dialer{NetDialer: &net.Dialer{Timeout: 5 * time.Second},
		// The certificate is self-signed. Callers check its fingerprint, or the pairing proof that covers it.
		Config: &tls.Config{InsecureSkipVerify: true, MinVersion: tls.VersionTLS13}}
	c, err := d.DialContext(ctx, "tcp", addr)
	if err != nil {
		return nil, "", err
	}
	return newLines(c), fingerprint(c.(*tls.Conn).ConnectionState().PeerCertificates[0].Raw), nil
}

func Pair(ctx context.Context, host, code, name string) (Pairing, error) {
	if len(clean(code)) != 12 {
		return Pairing{}, errors.New("the code has 12 characters, for example ABCD-EFGH-JKMN")
	}
	l, fp, err := dial(ctx, address(host))
	if err != nil {
		return Pairing{}, fmt.Errorf("the Zero does not answer at %s: %w", address(host), err)
	}
	defer l.c.Close()
	g := greeting{ID: Random(8), Name: name, Nonce: Random(16)}
	g.Proof = proof(code, "pc", fp, g.Nonce)
	var w welcome
	if err := l.send(g); err != nil {
		return Pairing{}, err
	}
	if err := l.recv(&w, 4096, 10*time.Second); err != nil {
		return Pairing{}, err
	}
	if w.Error != "" {
		return Pairing{}, errors.New(w.Error)
	}
	if !same(w.Proof, proof(code, "zero", fp, g.Nonce)) {
		return Pairing{}, errors.New("the answer did not come from your Zero, so nothing was paired")
	}
	return Pairing{ID: g.ID, Address: address(host), Fingerprint: fp, Token: w.Token, Zero: w.Name}, nil
}

var ErrUnpaired = errors.New("the Zero does not know this PC any more: pair again")

// Client is the PC's side of a running link.
type Client struct {
	mu sync.Mutex
	q  chan engine.Event
}

// Emit queues an event. It is dropped when no Zero is connected.
func (c *Client) Emit(ev engine.Event) {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.q == nil {
		return
	}
	select {
	case c.q <- ev:
	default: // the Zero stopped reading: start over instead of losing single events
		close(c.q)
		c.q = nil
	}
}

// Connect runs one connection until it ends.
func (c *Client) Connect(ctx context.Context, p Pairing, name string, command func(engine.Command)) error {
	l, fp, err := dial(ctx, p.Address)
	if err != nil {
		return err
	}
	defer l.c.Close()
	if fp != p.Fingerprint {
		return errors.New("another device answers at " + p.Address)
	}
	if err := l.send(greeting{ID: p.ID, Name: name, Token: p.Token}); err != nil {
		return err
	}
	var w welcome
	if err := l.recv(&w, 4096, 10*time.Second); err != nil {
		return err
	}
	if w.Error != "" {
		return ErrUnpaired
	}
	q, done := make(chan engine.Event, 1024), make(chan struct{})
	c.mu.Lock()
	c.q = q
	c.mu.Unlock()
	defer func() {
		close(done)
		c.mu.Lock()
		if c.q == q {
			c.q = nil
		}
		c.mu.Unlock()
	}()
	stop := context.AfterFunc(ctx, func() { l.c.Close() })
	defer stop()
	go l.keepAlive(done)
	go func() {
		defer l.c.Close()
		for {
			select {
			case <-done:
				return
			case ev, ok := <-q:
				if !ok || l.send(ev) != nil {
					return
				}
			}
		}
	}()
	command(engine.Command{T: "hello"})
	for {
		var cmd engine.Command
		if err := l.recv(&cmd, maxLine, silence); err != nil {
			if err == io.EOF {
				return errors.New("the Zero closed the connection")
			}
			return err
		}
		command(cmd)
	}
}

// Find asks the local network for the paired Zero and returns its address, or "".
func Find(p Pairing) string {
	c, err := net.ListenPacket("udp4", ":0")
	if err != nil {
		return ""
	}
	defer c.Close()
	id := p.Fingerprint[:16]
	targets := []net.IP{net.IPv4bcast}
	addrs, _ := net.InterfaceAddrs()
	for _, a := range addrs {
		if n, ok := a.(*net.IPNet); ok && n.IP.To4() != nil && !n.IP.IsLoopback() {
			ip, m := n.IP.To4(), net.IP(n.Mask).To4()
			b := make(net.IP, 4)
			for i := range b {
				b[i] = ip[i] | ^m[i]
			}
			targets = append(targets, b)
		}
	}
	for _, t := range targets {
		c.WriteTo([]byte(ask+id), &net.UDPAddr{IP: t, Port: Port})
	}
	c.SetReadDeadline(time.Now().Add(1500 * time.Millisecond))
	b := make([]byte, 200)
	for {
		n, from, err := c.ReadFrom(b)
		if err != nil {
			return ""
		}
		if string(b[:n]) == reply+id {
			return net.JoinHostPort(from.(*net.UDPAddr).IP.String(), fmt.Sprint(Port))
		}
	}
}
