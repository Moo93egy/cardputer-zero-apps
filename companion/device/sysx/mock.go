package sysx

import (
	"context"
	"os"
	"sync"
	"time"
)

// Mock behaves like a device with the sudo password "zero" and the Wi-Fi password "password".
type Mock struct {
	Info Status
	mu   sync.Mutex
	apps []App
	ok   bool
}

func NewMock(id, name, version string, port int) *Mock {
	return &Mock{Info: Status{ID: id, Name: name, Version: version, Model: "Cardputer Zero (demo)", OS: "Debian GNU/Linux 13 (trixie)",
		Uptime: 8040, Battery: 82, Temp: 47.2, CPU: 12, SwapTotal: 439 << 20, SwapFree: 380 << 20, MemTotal: 439 << 20, MemFree: 212 << 20, DiskTotal: 29 << 30, DiskFree: 21 << 30,
		SSID: "Home", Signal: 78, Port: port},
		apps: []App{{"zerolink", version, "ZeroLink", false}, {"meshcore", "1.0.0", "MeshCore", true}, {"cardterm", "0.0.1", "cardterm", true}}}
}

func (m *Mock) Status() Status {
	m.mu.Lock()
	defer m.mu.Unlock()
	s := m.Info
	s.IP = LocalIP()
	return s
}

func (m *Mock) Counts() (int, int) {
	apps, _ := m.Apps()
	return 1510 + len(apps), len(apps)
}

func (m *Mock) Details() Details {
	packages, apps := m.Counts()
	return Details{Kernel: "6.18.39+rpt-rpi-v8", Cores: 4, Freq: 600, FreqMax: 1000, Load: [3]float64{0.42, 0.61, 0.55}, Processes: 168,
		Packages: packages, Apps: apps, Volts: 3.91, Received: 812 << 20, Sent: 74 << 20,
		Disks: []Disk{{"/", 29 << 30, 21 << 30}, {"/media/zero/USB", 58 << 30, 40 << 30}},
		Top:   []Process{{"APPLaunch", 38 << 20}, {"zerolink", 19 << 20}, {"NetworkManager", 12 << 20}}}
}

func (m *Mock) ScanWifi(ctx context.Context, sudo string, cached bool) ([]Network, error) {
	time.Sleep(600 * time.Millisecond)
	cur := m.Status().SSID
	return []Network{{"Home", 78, "wpa", true, cur == "Home"}, {"Workshop", 61, "wpa", false, cur == "Workshop"},
		{"Cafe Guest", 44, "open", false, cur == "Cafe Guest"}, {"Office", 30, "enterprise", false, false}}, nil
}

func (m *Mock) ConnectWifi(ctx context.Context, ssid, psk string, hidden bool, sudo string) error {
	time.Sleep(time.Second)
	if ssid == "Workshop" && psk != "password" {
		return Errf("wrong_wifi_password", "%q did not accept the password.", ssid)
	}
	m.mu.Lock()
	m.Info.SSID = ssid
	m.mu.Unlock()
	return nil
}

func (m *Mock) Apps() ([]App, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	return append([]App{}, m.apps...), nil
}

func (m *Mock) CheckRoot(ctx context.Context, sudo string) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	switch {
	case m.ok || sudo == "zero":
		m.ok = true
		return nil
	case sudo == "":
		return Errf("need_password", "This step needs the password of the Cardputer Zero's user.")
	}
	return Errf("wrong_password", "The password was not accepted.")
}

func (m *Mock) KeepRoot(on bool) {}

func (m *Mock) set(pkg, version string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	keep := m.apps[:0]
	for _, a := range m.apps {
		if a.Pkg != pkg {
			keep = append(keep, a)
		}
	}
	m.apps = keep
	if version != "" {
		m.apps = append(m.apps, App{pkg, version, pkg, true})
	}
}

// Installed is called by the server, which knows the name and version.
func (m *Mock) Installed(pkg, version string) { m.set(pkg, version) }

func (m *Mock) InstallDeb(ctx context.Context, path string) error {
	time.Sleep(1500 * time.Millisecond)
	return nil
}

func (m *Mock) RemovePkg(ctx context.Context, pkg string) error {
	time.Sleep(700 * time.Millisecond)
	m.set(pkg, "")
	return nil
}

func (m *Mock) Power(ctx context.Context, action string) error { return nil }

func (m *Mock) Download(ctx context.Context, url, token, path, sum string, progress func(int)) error {
	for p := 0; p <= 100; p += 10 {
		progress(p)
		time.Sleep(200 * time.Millisecond)
	}
	return nil
}

// DebInfo reads real packages. What Download pretends to fetch is called "demo-app".
func (m *Mock) DebInfo(path string) (string, string, error) {
	if _, err := os.Stat(path); err != nil {
		return "demo-app", "1.0", nil
	}
	return DebInfo(path)
}
