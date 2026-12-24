// zeronod-pc connects the Claude Code sessions on this computer to the ZeroNod app on a Cardputer Zero.
package main

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"net/http"
	"os"
	"os/signal"
	"path/filepath"
	"syscall"
	"time"

	"zeronod/engine"
	"zeronod/link"
)

var version = "dev"

const usage = `ZeroNod helper %s

  zeronod-pc pair <address> <code>   connect to a Zero (its screen shows both), then run in the background
  zeronod-pc status                  show what is set up
  zeronod-pc start | stop            start or stop the background helper
  zeronod-pc run                     run in this window
  zeronod-pc unpair                  undo everything: hooks, autostart and pairing
`

type config struct {
	link.Pairing
	Hook   string `json:"hook"` // address for Claude Code's hooks, on this computer only
	Secret string `json:"secret"`
}

func dir() string {
	d, err := os.UserConfigDir()
	if err != nil {
		fail(err)
	}
	return filepath.Join(d, "zeronod")
}

func file() string { return filepath.Join(dir(), "pc.json") }

func fail(err error) {
	fmt.Fprintln(os.Stderr, "zeronod-pc:", err)
	os.Exit(1)
}

func load() (config, error) {
	var c config
	b, err := os.ReadFile(file())
	if err != nil {
		return c, errors.New("not paired yet: use  zeronod-pc pair <address> <code>")
	}
	return c, json.Unmarshal(b, &c)
}

func (c config) save() error {
	b, _ := json.MarshalIndent(c, "", "  ")
	return link.WriteFile(file(), b)
}

func name() string {
	n, _ := os.Hostname()
	if d := os.Getenv("WSL_DISTRO_NAME"); d != "" {
		n += " (" + d + ")"
	}
	return n
}

func main() {
	arg := ""
	if len(os.Args) > 1 {
		arg = os.Args[1]
	}
	switch arg {
	case "pair":
		if len(os.Args) != 4 {
			fail(errors.New("use  zeronod-pc pair <address> <code>"))
		}
		pair(os.Args[2], os.Args[3])
	case "run", "background":
		c, err := load()
		if err != nil {
			fail(err)
		}
		if err := run(c); err != nil {
			fail(err)
		}
	case "start":
		c, err := load()
		if err != nil {
			fail(err)
		}
		if running(c) {
			fmt.Println("Already running.")
			return
		}
		if err := background(); err != nil {
			fail(err)
		}
	case "stop":
		c, err := load()
		if err != nil {
			fail(err)
		}
		stop(c)
		fmt.Println("Stopped. It starts again when you sign in to this computer, or with  zeronod-pc start")
	case "status":
		status()
	case "unpair":
		unpair()
	case "version", "--version":
		fmt.Println(version)
	default:
		fmt.Printf(usage, version)
	}
}

func pair(host, code string) {
	ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
	defer cancel()
	p, err := link.Pair(ctx, host, code, name())
	if err != nil {
		fail(err)
	}
	c := config{Pairing: p, Secret: link.Random(16)}
	if old, err := load(); err == nil {
		stop(old)
		c.Hook, c.Secret = old.Hook, old.Secret
	}
	if c.Hook == "" {
		l, err := net.Listen("tcp", "127.0.0.1:0")
		if err != nil {
			fail(err)
		}
		c.Hook = l.Addr().String()
		l.Close()
	}
	if err := c.save(); err != nil {
		fail(err)
	}
	fmt.Println("Paired with", p.Zero)
	if err := engine.InstallHooks(engine.HookURL(c.Hook, c.Secret)); err != nil {
		fmt.Println("Claude Code's hooks could not be set, so sessions in a terminal cannot ask on the Zero:", err)
	} else {
		fmt.Println("Added hooks to Claude Code's settings. Restart sessions that are open now.")
	}
	if engine.FindClaude() == "" {
		fmt.Println("Note: the claude program was not found. Install Claude Code to start chats from the Zero.")
	}
	if err := autostart(true); err != nil {
		fmt.Println("Autostart could not be set up, so run  zeronod-pc start  after you sign in:", err)
	}
	if err := background(); err != nil {
		fail(err)
	}
	fmt.Println("The helper runs in the background now.")
}

func local(c config, method, what string) error {
	r, err := http.NewRequest(method, "http://"+c.Hook+"/"+what+"/"+c.Secret, nil)
	if err != nil {
		return err
	}
	res, err := (&http.Client{Timeout: 3 * time.Second}).Do(r)
	if err != nil {
		return err
	}
	res.Body.Close()
	if res.StatusCode != http.StatusOK {
		return errors.New(res.Status)
	}
	return nil
}

func running(c config) bool { return local(c, "GET", "alive") == nil }

func stop(c config) {
	if local(c, "POST", "stop") != nil {
		return
	}
	for range 60 { // open chats get a moment to finish
		if !running(c) {
			return
		}
		time.Sleep(200 * time.Millisecond)
	}
}

func status() {
	fmt.Println("Helper version:", version)
	if p := engine.FindClaude(); p != "" {
		fmt.Println("Claude Code:   ", p)
	} else {
		fmt.Println("Claude Code:    not found")
	}
	c, err := load()
	if err != nil {
		fmt.Println("Zero:           not paired")
		return
	}
	fmt.Println("Zero:          ", c.Zero, "at", c.Address)
	if running(c) {
		fmt.Println("Helper:         running")
	} else {
		fmt.Println("Helper:         not running (zeronod-pc start)")
	}
}

func unpair() {
	c, err := load()
	if err == nil {
		stop(c)
	}
	if err := autostart(false); err != nil {
		fmt.Println("Autostart:", err)
	}
	if err := engine.InstallHooks(""); err != nil {
		fail(err)
	}
	if err := os.RemoveAll(dir()); err != nil {
		fail(err)
	}
	fmt.Println("Removed the hooks, the autostart and the pairing.")
}

func run(c config) error {
	ctx, cancel := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer cancel()
	l, err := net.Listen("tcp", c.Hook)
	if err != nil {
		return fmt.Errorf("the helper already runs, or another program uses %s: %w", c.Hook, err)
	}
	var client link.Client
	home, _ := os.UserHomeDir()
	e := engine.New(engine.Config{Name: name(), Folder: filepath.Join(home, "claude"), Dir: dir(), Emit: client.Emit})
	mux := http.NewServeMux()
	mux.Handle("/", e.Hooks(c.Secret))
	mux.HandleFunc("GET /alive/"+c.Secret, func(http.ResponseWriter, *http.Request) {})
	mux.HandleFunc("POST /stop/"+c.Secret, func(http.ResponseWriter, *http.Request) { cancel() })
	srv := &http.Server{Handler: mux, ReadHeaderTimeout: 5 * time.Second}
	go srv.Serve(l)
	ended := make(chan struct{})
	go func() { e.Run(ctx); close(ended) }()
	fmt.Println("Waiting for", c.Zero, "at", c.Address)
	said := ""
	for ctx.Err() == nil {
		began := time.Now()
		// Commands run in order, but a slow one must not hold up the connection.
		cmds := make(chan engine.Command, 64)
		go func() {
			for cmd := range cmds {
				e.Handle(cmd)
			}
		}()
		err := client.Connect(ctx, c.Pairing, name(), func(cmd engine.Command) {
			select {
			case cmds <- cmd:
			case <-ctx.Done():
			}
		})
		close(cmds)
		e.Detach()
		if ctx.Err() != nil {
			break
		}
		if err != nil && err.Error() != said {
			said = err.Error()
			fmt.Println(said)
		}
		wait := 5 * time.Second
		if errors.Is(err, link.ErrUnpaired) {
			wait = time.Minute
		} else if time.Since(began) < 30*time.Second {
			if a := link.Find(c.Pairing); a != "" && a != c.Address {
				c.Address, wait = a, 0
				c.save()
			}
		}
		select {
		case <-ctx.Done():
		case <-time.After(wait):
		}
	}
	<-ended // "stop" waits until this address is closed, so the chats must have ended first
	srv.Close()
	return nil
}
