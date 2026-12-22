package sysx

import (
	"bufio"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"net"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"syscall"
	"time"
)

type Real struct {
	ID, Name, Version string
	Port              int
	sudo              sudoer
}

func readFile(p string) string {
	b, _ := os.ReadFile(p)
	return strings.Trim(string(b), "\x00 \n\t")
}

func field(text, key string) string {
	for _, l := range strings.Split(text, "\n") {
		if v, ok := strings.CutPrefix(l, key); ok {
			return strings.Trim(strings.TrimSpace(v), `"`)
		}
	}
	return ""
}

func kb(s string) int64 {
	n, _ := strconv.ParseInt(strings.TrimSuffix(s, " kB"), 10, 64)
	return n * 1024
}

// LocalIP is the address phones on the same network reach.
func LocalIP() string {
	best := ""
	ifs, _ := net.Interfaces()
	for _, i := range ifs {
		if i.Flags&net.FlagUp == 0 || i.Flags&net.FlagLoopback != 0 {
			continue
		}
		addrs, _ := i.Addrs()
		for _, a := range addrs {
			ip, ok := a.(*net.IPNet)
			if !ok || ip.IP.To4() == nil || ip.IP.IsLinkLocalUnicast() {
				continue
			}
			if strings.HasPrefix(i.Name, "wl") {
				return ip.IP.String()
			}
			if best == "" && !strings.HasPrefix(i.Name, "docker") && !strings.HasPrefix(i.Name, "tailscale") {
				best = ip.IP.String()
			}
		}
	}
	return best
}

func (r *Real) Status() Status {
	s := Status{ID: r.ID, Name: r.Name, Version: r.Version, Battery: -1, Port: r.Port, IP: LocalIP()}
	s.Model = readFile("/proc/device-tree/model")
	s.OS = field(readFile("/etc/os-release"), "PRETTY_NAME=")
	up, _ := strconv.ParseFloat(strings.Split(readFile("/proc/uptime")+" ", " ")[0], 64)
	s.Uptime = int64(up)
	mem := readFile("/proc/meminfo")
	s.MemTotal, s.MemFree = kb(field(mem, "MemTotal:")), kb(field(mem, "MemAvailable:"))
	var fs syscall.Statfs_t
	if syscall.Statfs("/", &fs) == nil {
		s.DiskTotal, s.DiskFree = int64(fs.Blocks)*fs.Bsize, int64(fs.Bavail)*fs.Bsize
	}
	if t, err := strconv.ParseFloat(readFile("/sys/class/thermal/thermal_zone0/temp"), 64); err == nil {
		s.Temp = t / 1000
	}
	bats, _ := filepath.Glob("/sys/class/power_supply/*/type")
	for _, t := range bats {
		dir := filepath.Dir(t)
		if readFile(t) != "Battery" {
			continue
		}
		if c, err := strconv.Atoi(readFile(dir + "/capacity")); err == nil {
			s.Battery = c
			st := readFile(dir + "/status")
			s.Charging = st == "Charging" || st == "Full"
			break
		}
	}
	if n, err := newNM(); err == nil {
		if dev, err := n.wifiDevice(); err == nil {
			if a, ok := n.current(dev); ok {
				s.SSID, s.Signal = a.ssid, a.signal
			}
		}
	}
	return s
}

func (r *Real) ScanWifi(ctx context.Context) ([]Network, error) {
	n, err := newNM()
	if err != nil {
		return nil, err
	}
	return n.list(ctx)
}

func (r *Real) ConnectWifi(ctx context.Context, ssid, psk string, hidden bool, sudo string) error {
	req := WifiRequest{ssid, psk, hidden}
	err := JoinWifi(ctx, req)
	if !errors.Is(err, errDenied) {
		return err
	}
	if err := r.sudo.check(ctx, sudo); err != nil {
		return err
	}
	self, err := os.Executable()
	if err != nil {
		return err
	}
	in, _ := json.Marshal(req)
	out, runErr := r.sudo.run(ctx, in, self, "root-wifi")
	if runErr == nil {
		return nil
	}
	lines := strings.Split(strings.TrimSpace(string(out)), "\n")
	var e Error
	if json.Unmarshal([]byte(lines[len(lines)-1]), &e) == nil && e.Code != "" {
		return &e
	}
	return Errf("wifi_failed", "%s", lines[len(lines)-1])
}

const launcherDir = "/usr/share/APPLaunch/applications/"

func (r *Real) Apps() ([]App, error) {
	out, err := exec.Command("dpkg-query", "-W", "-f=${Package}\t${Version}\t${db:Status-Status}\n").Output()
	if err != nil {
		return nil, Errf("failed", "dpkg-query: %v", err)
	}
	apps := []App{}
	for _, l := range strings.Split(string(out), "\n") {
		f := strings.Split(l, "\t")
		if len(f) != 3 || f[2] != "installed" {
			continue
		}
		list, err := os.Open("/var/lib/dpkg/info/" + f[0] + ".list")
		if err != nil {
			if list, err = os.Open("/var/lib/dpkg/info/" + f[0] + ":arm64.list"); err != nil {
				continue
			}
		}
		sc := bufio.NewScanner(list)
		for sc.Scan() {
			if p := sc.Text(); strings.HasPrefix(p, launcherDir) && strings.HasSuffix(p, ".desktop") {
				title := field(readFile(p), "Name=")
				if title == "" {
					title = f[0]
				}
				apps = append(apps, App{Pkg: f[0], Version: f[1], Title: title})
				break
			}
		}
		list.Close()
	}
	return apps, nil
}

func (r *Real) CheckRoot(ctx context.Context, sudo string) error { return r.sudo.check(ctx, sudo) }

// apt runs in a unit of its own, so installing an update of ZeroLink does not stop itself half way.
func (r *Real) apt(ctx context.Context, args ...string) error {
	cmd := append([]string{"systemd-run", "--quiet", "--wait", "--pipe", "--collect",
		"--setenv=DEBIAN_FRONTEND=noninteractive", "apt-get", "-y", "-o", "DPkg::Lock::Timeout=180"}, args...)
	out, err := r.sudo.run(ctx, nil, cmd...)
	if err != nil {
		return Errf("failed", "%s", tail(string(out), err))
	}
	return nil
}

func tail(out string, err error) string {
	lines := strings.Split(strings.TrimSpace(out), "\n")
	for _, l := range lines {
		if strings.HasPrefix(l, "E: ") || strings.HasPrefix(l, "dpkg: error") {
			return l
		}
	}
	if l := lines[len(lines)-1]; l != "" {
		return l
	}
	return err.Error()
}

func (r *Real) InstallDeb(ctx context.Context, path string) error {
	return r.apt(ctx, "--no-install-recommends", "--allow-downgrades", "install", path)
}

func (r *Real) RemovePkg(ctx context.Context, pkg string) error { return r.apt(ctx, "remove", pkg) }

func (r *Real) Power(ctx context.Context, action string) error {
	out, err := r.sudo.run(ctx, nil, "systemctl", "--no-block", action)
	if err != nil {
		return Errf("failed", "%s", tail(string(out), err))
	}
	return nil
}

func (r *Real) Download(ctx context.Context, url, path, sum string, progress func(int)) error {
	return Fetch(ctx, url, path, sum, progress)
}

// Fetch downloads over HTTPS and checks the SHA-256.
func Fetch(ctx context.Context, url, path, sum string, progress func(int)) error {
	if !strings.HasPrefix(url, "https://") {
		return Errf("failed", "The catalogue has no secure download link.")
	}
	req, err := http.NewRequestWithContext(ctx, "GET", url, nil)
	if err != nil {
		return err
	}
	res, err := http.DefaultClient.Do(req)
	if err != nil {
		return Errf("needs_wifi", "Download failed: %v", err)
	}
	defer res.Body.Close()
	if res.StatusCode != 200 {
		return Errf("failed", "Download failed: %s", res.Status)
	}
	f, err := os.Create(path)
	if err != nil {
		return err
	}
	defer f.Close()
	h := sha256.New()
	buf := make([]byte, 128<<10)
	var done int64
	last := time.Time{}
	for {
		n, err := res.Body.Read(buf)
		if n > 0 {
			h.Write(buf[:n])
			if _, werr := f.Write(buf[:n]); werr != nil {
				return Errf("failed", "%v", werr)
			}
			done += int64(n)
			if res.ContentLength > 0 && time.Since(last) > 300*time.Millisecond {
				last = time.Now()
				progress(int(done * 100 / res.ContentLength))
			}
		}
		if err == io.EOF {
			break
		}
		if err != nil {
			return Errf("needs_wifi", "Download failed: %v", err)
		}
	}
	if hex.EncodeToString(h.Sum(nil)) != strings.ToLower(sum) {
		return Errf("failed", "The download does not match the checksum in the catalogue.")
	}
	return f.Close()
}

var PkgName = regexp.MustCompile(`^[a-z0-9][a-z0-9+.-]{1,80}$`)

// DebInfo reads package name and version from a .deb.
func DebInfo(path string) (pkg, version string, err error) {
	get := func(f string) string {
		out, _ := exec.Command("dpkg-deb", "-f", path, f).Output()
		return strings.TrimSpace(string(out))
	}
	pkg, version = get("Package"), get("Version")
	if !PkgName.MatchString(pkg) {
		return "", "", Errf("bad_request", "This is not a valid .deb file.")
	}
	if a := get("Architecture"); a != "arm64" && a != "all" {
		return "", "", Errf("unsupported", "This package is for %s, not for the Cardputer Zero (arm64).", a)
	}
	return pkg, version, nil
}
