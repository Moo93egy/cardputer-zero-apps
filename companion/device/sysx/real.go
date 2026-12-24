package sysx

import (
	"bufio"
	"cmp"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"

	"github.com/godbus/dbus/v5"
)

type Real struct {
	ID, Name, Version string
	Port              int
	sudo              sudoer

	cpu    cpuMeter
	counts counter

	launcherMu sync.Mutex
	launchers  map[string]string // the launcher file of "package version", empty if it has none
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
	s := Status{ID: r.ID, Name: r.Name, Version: r.Version, Battery: -1, CPU: r.cpu.percent(), Port: r.Port, IP: LocalIP()}
	s.Model = readFile("/proc/device-tree/model")
	s.OS = field(readFile("/etc/os-release"), "PRETTY_NAME=")
	up, _ := strconv.ParseFloat(strings.Split(readFile("/proc/uptime")+" ", " ")[0], 64)
	s.Uptime = int64(up)
	mem := readFile("/proc/meminfo")
	s.MemTotal, s.MemFree = kb(field(mem, "MemTotal:")), kb(field(mem, "MemAvailable:"))
	s.SwapTotal, s.SwapFree = kb(field(mem, "SwapTotal:")), kb(field(mem, "SwapFree:"))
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

func (r *Real) ScanWifi(ctx context.Context, sudo string, cached bool) ([]Network, error) {
	n, err := newNM()
	if err != nil {
		return nil, err
	}
	dev, err := n.wifiDevice()
	if err != nil {
		return nil, err
	}
	last := n.lastScan(dev)
	err = n.bus.Object(nm, dev).Call(nm+".Device.Wireless.RequestScan", 0, map[string]dbus.Variant{}).Err
	if denied(err) && !cached && (last < 0 || sinceBoot()-last > time.Minute) {
		if err = r.CheckRoot(ctx, sudo); err != nil {
			return nil, err
		}
		_, err = r.sudo.run(ctx, nil, "nmcli", "device", "wifi", "rescan")
	}
	if err == nil {
		n.awaitScan(ctx, dev, last)
	} // else a scan ran a moment ago: its results are still good
	return n.list(dev), nil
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
		p := r.launcher(f[0], f[1])
		if p == "" {
			continue
		}
		title := field(readFile(p), "Name=")
		if title == "" {
			title = f[0]
		}
		apps = append(apps, App{Pkg: f[0], Version: f[1], Title: title})
	}
	return apps, nil
}

// launcher finds the launcher file of a package. The answer is remembered, because the file lists of
// all packages are megabytes that the device would read from its card after every install.
func (r *Real) launcher(pkg, version string) string {
	r.launcherMu.Lock()
	defer r.launcherMu.Unlock()
	key := pkg + " " + version
	if p, ok := r.launchers[key]; ok {
		return p
	}
	list, err := os.Open("/var/lib/dpkg/info/" + pkg + ".list")
	if err != nil {
		if list, err = os.Open("/var/lib/dpkg/info/" + pkg + ":arm64.list"); err != nil {
			return ""
		}
	}
	defer list.Close()
	found := ""
	for sc := bufio.NewScanner(list); found == "" && sc.Scan(); {
		if p := sc.Text(); strings.HasPrefix(p, launcherDir) && strings.HasSuffix(p, ".desktop") {
			found = p
		}
	}
	if r.launchers == nil {
		r.launchers = map[string]string{}
	}
	r.launchers[key] = found
	return found
}

func (r *Real) CheckRoot(ctx context.Context, sudo string) error { return r.sudo.check(ctx, sudo) }

// KeepRoot remembers the password for as long as jobs wait for it.
func (r *Real) KeepRoot(on bool) { r.sudo.keep(on) }

// InstallLimit ends an installer that hangs, so that it does not block the jobs behind it.
func InstallLimit() time.Duration {
	if d, err := time.ParseDuration(os.Getenv("ZEROLINK_INSTALL_LIMIT")); err == nil { // for tests
		return d
	}
	return 20 * time.Minute
}

var errHung = errors.New("the installer hung")

// unit runs a command as root in a systemd unit of its own, so installing an update of ZeroLink does
// not stop itself half way. systemd ends it after limit: this service may not kill root's processes.
func (r *Real) unit(limit time.Duration, args ...string) ([]byte, error) {
	cmd := append([]string{"systemd-run", "--quiet", "--wait", "--pipe", "--collect",
		"--property=RuntimeMaxSec=" + strconv.Itoa(int(limit.Seconds())), "--property=TimeoutStopSec=10",
		"--property=Nice=10", "--property=IOSchedulingPriority=7", // the device stays usable
		"--setenv=DEBIAN_FRONTEND=noninteractive"}, args...)
	start := time.Now()
	out, err := r.sudo.run(context.Background(), nil, cmd...)
	if err != nil && time.Since(start) >= limit {
		return out, errHung
	}
	return out, err
}

func (r *Real) apt(args ...string) error {
	// An update keeps settings files that were changed on the device, because nobody can answer dpkg's question.
	out, err := r.unit(InstallLimit(), append([]string{"apt-get", "-y", "-o", "DPkg::Lock::Timeout=180",
		"-o", "Dpkg::Options::=--force-confdef", "-o", "Dpkg::Options::=--force-confold"}, args...)...)
	if err == errHung {
		return err
	}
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

// install uses dpkg alone when nothing else has to be installed: apt needs about 150 MB of memory,
// which is nearly half of what the device has.
func (r *Real) install(path string) error {
	if dependenciesMet(path) {
		out, err := r.unit(InstallLimit(), "dpkg", "--force-confdef", "--force-confold", "-i", path)
		if err == nil || err == errHung {
			return err
		}
		text := string(out)
		if !strings.Contains(text, "lock") && !strings.Contains(text, "dependency problems") && !strings.Contains(text, "conflicting packages") {
			return Errf("failed", "%s", tail(text, err))
		}
	}
	return r.apt("--no-install-recommends", "--allow-downgrades", "--reinstall", "install", path)
}

func (r *Real) InstallDeb(ctx context.Context, path string) error {
	pkg, version, err := DebInfo(path)
	if err != nil {
		return err
	}
	r.launcherMu.Lock()
	delete(r.launchers, pkg+" "+version)
	r.launcherMu.Unlock()
	if err := r.install(path); err != errHung {
		return err
	}
	// apt would start the same installer again with every later app, so a half installed one has to go.
	state, _ := exec.Command("dpkg-query", "-W", "-f=${db:Status-Status}", pkg).Output()
	if string(state) == "installed" {
		return Errf("failed", "The installer did not finish in time and was stopped.")
	}
	if out, err := r.unit(time.Minute, "dpkg", "--force-depends", "--force-remove-reinstreq", "--remove", pkg); err != nil {
		return Errf("failed", "The installer did not finish in time. Removing the half installed app failed: %s", tail(string(out), err))
	}
	return Errf("failed", "The installer did not finish in time, so the app was removed again.")
}

func (r *Real) RemovePkg(ctx context.Context, pkg string) error {
	out, err := r.unit(InstallLimit(), "dpkg", "--remove", pkg) // see install
	if err != nil && err != errHung {
		if text := string(out); !strings.Contains(text, "lock") && !strings.Contains(text, "dependency problems") {
			return Errf("failed", "%s", tail(text, err))
		}
		err = r.apt("remove", pkg)
	}
	if err == errHung {
		return Errf("failed", "Removing did not finish in time and was stopped.")
	}
	return err
}

func (r *Real) Power(ctx context.Context, action string) error {
	out, err := r.sudo.run(ctx, nil, "systemctl", "--no-block", action)
	if err != nil {
		return Errf("failed", "%s", tail(string(out), err))
	}
	return nil
}

func (r *Real) Download(ctx context.Context, url, token, path, sum string, progress func(int)) error {
	return Fetch(ctx, url, token, path, sum, progress)
}

// stall is how long a download may go without any data.
var stall = time.Minute

// Fetch downloads over HTTPS and checks the SHA-256. With a token, from is an address of GitHub's API.
func Fetch(ctx context.Context, from, token, path, sum string, progress func(int)) error {
	if !strings.HasPrefix(from, "https://") {
		return Errf("failed", "There is no secure download link.")
	}
	ctx, cancel := context.WithCancelCause(ctx)
	defer cancel(nil)
	watch := time.AfterFunc(stall, func() { cancel(errors.New("no data for a minute")) })
	defer watch.Stop()
	req, err := http.NewRequestWithContext(ctx, "GET", from, nil)
	if err != nil {
		return Errf("bad_request", "This is not a download link.")
	}
	if token != "" {
		req.Header.Set("Authorization", "Bearer "+token)       // not sent on to the host that GitHub redirects to
		req.Header.Set("Accept", "application/vnd.github.raw") // a file in a branch
		if strings.Contains(from, "/releases/assets/") {
			req.Header.Set("Accept", "application/octet-stream")
		}
	}
	res, err := http.DefaultClient.Do(req)
	if err != nil {
		var u *url.Error
		if errors.As(err, &u) {
			err = u.Err // without the address, which may hold the key to a private file
		}
		return Errf("needs_wifi", "Download failed: %v", cmp.Or(context.Cause(ctx), err))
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
			watch.Reset(stall)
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
			return Errf("needs_wifi", "Download failed: %v", cmp.Or(context.Cause(ctx), err))
		}
	}
	if sum != "" && hex.EncodeToString(h.Sum(nil)) != strings.ToLower(sum) {
		return Errf("failed", "The download does not match its checksum.")
	}
	return f.Close()
}

var PkgName = regexp.MustCompile(`^[a-z0-9][a-z0-9+.-]{1,80}$`)

// DebInfo reads package name and version from a .deb.
func (r *Real) DebInfo(path string) (pkg, version string, err error) { return DebInfo(path) }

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
