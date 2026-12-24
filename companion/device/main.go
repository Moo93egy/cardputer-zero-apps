// ZeroLink connects a Cardputer Zero to its Android companion app and to a web page for other phones.
//
//	zerolink serve      the background service (systemd, normal user)
//	zerolink            the app on the device's screen
//	zerolink open       starts the service again after it was closed
//	zerolink close      ends the service until it is opened again
//	zerolink link       opens pairing and prints the link, for testing over SSH ("link web" for a browser)
//	zerolink root-wifi  joins a network, started with sudo by the service
package main

import (
	"context"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"os"
	"os/exec"
	"os/signal"
	"path/filepath"
	"runtime/debug"
	"strings"
	"syscall"
	"time"

	"zerolink/ble"
	"zerolink/screen"
	"zerolink/secure"
	"zerolink/sysx"
)

var version = "dev"

func copyFile(from, to string) error {
	in, err := os.Open(from)
	if err != nil {
		return err
	}
	defer in.Close()
	out, err := os.Create(to)
	if err != nil {
		return err
	}
	if _, err := io.Copy(out, in); err != nil {
		out.Close()
		return err
	}
	return out.Close()
}

func main() {
	log.SetFlags(0)
	debug.SetGCPercent(25) // little is in use, so collecting often costs less than letting it grow
	cmd := "screen"
	args := os.Args[1:]
	if len(args) > 0 && !strings.HasPrefix(args[0], "-") {
		cmd, args = args[0], args[1:]
	}
	fs := flag.NewFlagSet(cmd, flag.ExitOnError)
	dir := fs.String("dir", dataDir, "data folder")
	port := fs.Int("port", 8637, "TCP port")
	web := fs.Int("web", 8638, "port of the web page")
	mock := fs.Bool("mock", false, "pretend to be a device (for app development)")
	regURL := fs.String("registry", registryURL, "store catalogue, a URL or an absolute path")
	noBLE := fs.Bool("no-ble", false, "do not use Bluetooth")
	fs.Parse(args)
	sock := screenSocket(*dir)
	var err error
	switch cmd {
	case "serve":
		err = serve(*dir, sock, *port, *web, *mock, *noBLE, *regURL)
	case "screen":
		err = screen.Run(sock)
	case "shots":
		err = screen.Shots(sock, fs.Arg(0))
	case "open":
		err = screen.Open(sock)
	case "close":
		err = screen.Close(sock)
	case "link":
		err = printLink(sock, fs.Arg(0))
	case "root-wifi":
		err = rootWifi()
	case "version":
		fmt.Println(version)
	default:
		err = fmt.Errorf("unknown command %q", cmd)
	}
	if err != nil {
		log.Fatal(err)
	}
}

func rootWifi() error {
	var r sysx.WifiRequest
	if err := json.NewDecoder(io.LimitReader(os.Stdin, 4096)).Decode(&r); err != nil {
		return err
	}
	ctx, cancel := context.WithTimeout(context.Background(), time.Minute)
	defer cancel()
	err := sysx.JoinWifi(ctx, r)
	if err == nil {
		return nil
	}
	e, ok := err.(*sysx.Error)
	if !ok {
		e = sysx.Errf("wifi_failed", "%v", err)
	}
	b, _ := json.Marshal(e)
	fmt.Println(string(b))
	os.Exit(1)
	return nil
}

func printLink(sock, kind string) error {
	c := http.Client{Transport: &http.Transport{DialContext: func(ctx context.Context, _, _ string) (net.Conn, error) {
		return net.Dial("unix", sock)
	}}}
	res, err := c.Post("http://zerolink/pair?"+kind, "", nil)
	if err != nil {
		return err
	}
	defer res.Body.Close()
	b, err := io.ReadAll(res.Body)
	fmt.Println(string(b))
	return err
}

func deviceName() string {
	h, _ := os.Hostname()
	if h == "" || h == "localhost" {
		return "Cardputer Zero"
	}
	return h
}

func serve(dir, sock string, port, webPort int, mock, noBLE bool, regURL string) error {
	st, err := openState(dir)
	if err != nil {
		return err
	}
	l, opened, err := listenScreen(sock)
	if err != nil {
		return err
	}
	if off := filepath.Join(dir, offFile); opened {
		os.Remove(off)
	} else if _, err := os.Stat(off); err == nil {
		log.Printf("closed from the screen, off until the app is opened")
		return nil
	}
	old, _ := filepath.Glob(filepath.Join(dir, "staging", "*"))
	for _, f := range old {
		os.Remove(f)
	}
	home, err := os.UserHomeDir()
	if err != nil {
		home = dir
	}
	var sys sysx.System = &sysx.Real{ID: st.ID, Name: deviceName(), Version: version, Port: port}
	if mock {
		sys = sysx.NewMock(st.ID, "Cardputer Zero", version, port)
		home = dir
	}
	s := newServer(st, sys, &registry{url: regURL}, home)
	if _, err := s.listen(fmt.Sprintf(":%d", port)); err != nil {
		return err
	}
	s.listenWeb(webPort)
	var bt *ble.Server
	if !noBLE {
		bt, err = ble.Start(st.ID, func(c secure.Conn) { s.serve(c, nil) })
		if err != nil {
			log.Printf("bluetooth: %v", err)
		}
	}
	go http.Serve(l, s.screenAPI(bt))
	log.Printf("ZeroLink %s: port %d, device %s", version, port, st.ID)
	stop := make(chan os.Signal, 1)
	signal.Notify(stop, syscall.SIGTERM, syscall.SIGINT)
	select {
	case <-stop:
	case <-s.done:
		time.Sleep(300 * time.Millisecond) // for the last messages to the phone
		if bt != nil {
			bt.Stop()
		}
		log.Printf("closed from the screen, off until the app is opened")
	}
	return nil
}

// screenAPI serves the device's own screen over a socket only its user can open.
func (s *server) screenAPI(bt *ble.Server) http.Handler {
	m := http.NewServeMux()
	m.HandleFunc("GET /info", func(w http.ResponseWriter, r *http.Request) {
		freeSoon()
		st := s.sys.Status()
		in := screen.Info{Name: st.Name, IP: st.IP, SSID: st.SSID, BTError: "Bluetooth is off", Phones: []screen.Phone{}}
		if bt != nil {
			in.Bluetooth, in.BTError = bt.State()
		} else if _, mock := s.sys.(*sysx.Mock); mock {
			in.Bluetooth = true
		}
		for _, p := range s.st.phones() {
			in.Phones = append(in.Phones, screen.Phone{ID: p.ID, Name: p.Name})
		}
		in.Status = st
		in.Packages, in.Apps = s.sys.Counts()
		s.mu.Lock()
		in.Paired = s.pairedTo
		s.mu.Unlock()
		for _, j := range s.listJobs() {
			switch j.State {
			case "downloading":
				in.Job = fmt.Sprintf("Downloading %s  %d%%", j.Title, j.Percent)
			case "installing":
				in.Job = "Installing " + j.Title
			case "removing":
				in.Job = "Removing " + j.Title
			}
		}
		json.NewEncoder(w).Encode(in)
	})
	m.HandleFunc("POST /open", func(w http.ResponseWriter, r *http.Request) { s.open() })
	m.HandleFunc("POST /close", func(w http.ResponseWriter, r *http.Request) {
		// The app also ends when the device restarts, and then the service should be back afterwards.
		out, _ := exec.Command("systemctl", "is-system-running").Output()
		s.close(strings.TrimSpace(string(out)) != "stopping")
	})
	m.HandleFunc("POST /pair", func(w http.ResponseWriter, r *http.Request) {
		if bt != nil {
			bt.PowerOn()
		}
		if r.URL.Query().Has("web") {
			io.WriteString(w, s.webLink())
			return
		}
		io.WriteString(w, s.openPairing())
	})
	m.HandleFunc("POST /unpair", func(w http.ResponseWriter, r *http.Request) { s.closePairing() })
	m.HandleFunc("POST /forget", func(w http.ResponseWriter, r *http.Request) {
		if err := s.removePhone(r.URL.Query().Get("id")); err != nil {
			http.Error(w, err.Error(), 404)
		}
	})
	return m
}
