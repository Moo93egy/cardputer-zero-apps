// ZeroLink connects a Cardputer Zero to its Android companion app.
//
//	zerolink serve      the background service (systemd, normal user)
//	zerolink            the app on the device's screen
//	zerolink link       opens pairing and prints the link, for testing over SSH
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
	"os/signal"
	"path/filepath"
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
	cmd := "screen"
	args := os.Args[1:]
	if len(args) > 0 && !strings.HasPrefix(args[0], "-") {
		cmd, args = args[0], args[1:]
	}
	fs := flag.NewFlagSet(cmd, flag.ExitOnError)
	dir := fs.String("dir", "/var/lib/zerolink", "data folder")
	port := fs.Int("port", 8637, "TCP port")
	mock := fs.Bool("mock", false, "pretend to be a device (for app development)")
	regURL := fs.String("registry", registryURL, "store catalogue, a URL or an absolute path")
	noBLE := fs.Bool("no-ble", false, "do not use Bluetooth")
	fs.Parse(args)
	sock := filepath.Join(*dir, "screen.sock")
	var err error
	switch cmd {
	case "serve":
		err = serve(*dir, sock, *port, *mock, *noBLE, *regURL)
	case "screen":
		err = screen.Run(sock)
	case "shots":
		err = screen.Shots(sock, fs.Arg(0))
	case "link":
		err = printLink(sock)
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

func printLink(sock string) error {
	c := http.Client{Transport: &http.Transport{DialContext: func(ctx context.Context, _, _ string) (net.Conn, error) {
		return net.Dial("unix", sock)
	}}}
	res, err := c.Post("http://zerolink/pair", "", nil)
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

func serve(dir, sock string, port int, mock, noBLE bool, regURL string) error {
	st, err := openState(dir)
	if err != nil {
		return err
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
	var bt *ble.Server
	if !noBLE {
		bt, err = ble.Start("ZeroLink-"+strings.ToUpper(st.ID[len(st.ID)-4:]), func(c secure.Conn) { s.serve(c, nil) })
		if err != nil {
			log.Printf("bluetooth: %v", err)
		}
	}
	os.Remove(sock)
	l, err := net.Listen("unix", sock)
	if err != nil {
		return err
	}
	os.Chmod(sock, 0o600)
	go http.Serve(l, s.screenAPI(bt))
	log.Printf("ZeroLink %s: port %d, device %s", version, port, st.ID)
	stop := make(chan os.Signal, 1)
	signal.Notify(stop, syscall.SIGTERM, syscall.SIGINT)
	<-stop
	return nil
}

// screenAPI serves the device's own screen over a socket only its user can open.
func (s *server) screenAPI(bt *ble.Server) http.Handler {
	m := http.NewServeMux()
	m.HandleFunc("GET /info", func(w http.ResponseWriter, r *http.Request) {
		st := s.sys.Status()
		in := screen.Info{Name: st.Name, IP: st.IP, SSID: st.SSID, BTError: "Bluetooth is off", Album: s.album(), Phones: []screen.Phone{}}
		if bt != nil {
			in.Bluetooth, in.BTError = bt.State()
		}
		for _, p := range s.st.phones() {
			in.Phones = append(in.Phones, screen.Phone{ID: p.ID, Name: p.Name})
		}
		_, err := os.Stat(filepath.Join(s.st.dir, "badge"))
		in.Badge = err == nil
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
	m.HandleFunc("GET /badge", func(w http.ResponseWriter, r *http.Request) { http.ServeFile(w, r, filepath.Join(s.st.dir, "badge")) })
	m.HandleFunc("GET /album/{id}", func(w http.ResponseWriter, r *http.Request) {
		http.ServeFile(w, r, filepath.Join(s.st.dir, "album", filepath.Base(r.PathValue("id"))))
	})
	m.HandleFunc("POST /pair", func(w http.ResponseWriter, r *http.Request) {
		if bt != nil {
			bt.PowerOn()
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
