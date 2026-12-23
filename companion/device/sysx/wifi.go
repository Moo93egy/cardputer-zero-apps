package sysx

import (
	"context"
	"errors"
	"sort"
	"strings"
	"time"

	"github.com/godbus/dbus/v5"
	"golang.org/x/sys/unix"
)

const (
	nm     = "org.freedesktop.NetworkManager"
	nmPath = dbus.ObjectPath("/org/freedesktop/NetworkManager")
)

type nmClient struct{ bus *dbus.Conn }

func newNM() (*nmClient, error) {
	bus, err := dbus.SystemBus()
	if err != nil {
		return nil, Errf("failed", "No system bus: %v", err)
	}
	return &nmClient{bus}, nil
}

func (n *nmClient) prop(p dbus.ObjectPath, iface, name string) any {
	v, err := n.bus.Object(nm, p).GetProperty(nm + iface + "." + name)
	if err != nil {
		return nil
	}
	return v.Value()
}

func (n *nmClient) wifiDevice() (dbus.ObjectPath, error) {
	var devs []dbus.ObjectPath
	if err := n.bus.Object(nm, nmPath).Call(nm+".GetDevices", 0).Store(&devs); err != nil {
		return "", Errf("wifi_failed", "NetworkManager is not running: %v", err)
	}
	for _, d := range devs {
		if t, _ := n.prop(d, ".Device", "DeviceType").(uint32); t == 2 {
			return d, nil
		}
	}
	return "", Errf("wifi_failed", "No Wi-Fi adapter found.")
}

type ap struct {
	path     dbus.ObjectPath
	ssid     string
	signal   int
	security string
}

func (n *nmClient) readAP(p dbus.ObjectPath) ap {
	raw, _ := n.prop(p, ".AccessPoint", "Ssid").([]byte)
	sig, _ := n.prop(p, ".AccessPoint", "Strength").(byte)
	flags, _ := n.prop(p, ".AccessPoint", "Flags").(uint32)
	wpa, _ := n.prop(p, ".AccessPoint", "WpaFlags").(uint32)
	rsn, _ := n.prop(p, ".AccessPoint", "RsnFlags").(uint32)
	return ap{p, string(raw), int(sig), security(flags, wpa, rsn)}
}

func security(flags, wpa, rsn uint32) string {
	const psk, eap, sae = 0x100, 0x200, 0x400
	all := wpa | rsn
	switch {
	case all&psk != 0:
		return "wpa"
	case all&sae != 0:
		return "sae"
	case all&eap != 0:
		return "enterprise"
	case flags&1 != 0:
		return "wep"
	}
	return "open"
}

func (n *nmClient) aps(dev dbus.ObjectPath) []ap {
	paths, _ := n.prop(dev, ".Device.Wireless", "AccessPoints").([]dbus.ObjectPath)
	var out []ap
	for _, p := range paths {
		if a := n.readAP(p); a.ssid != "" {
			out = append(out, a)
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i].signal > out[j].signal })
	return out
}

// lastScan is the time since boot of the last scan, or negative if there was none.
func (n *nmClient) lastScan(dev dbus.ObjectPath) time.Duration {
	ms, ok := n.prop(dev, ".Device.Wireless", "LastScan").(int64)
	if !ok || ms < 0 {
		return -1
	}
	return time.Duration(ms) * time.Millisecond
}

func sinceBoot() time.Duration {
	var t unix.Timespec
	unix.ClockGettime(unix.CLOCK_BOOTTIME, &t)
	return time.Duration(t.Nano())
}

func (n *nmClient) awaitScan(ctx context.Context, dev dbus.ObjectPath, last time.Duration) {
	for i := 0; i < 40 && n.lastScan(dev) == last; i++ {
		select {
		case <-ctx.Done():
			return
		case <-time.After(250 * time.Millisecond):
		}
	}
}

// saved returns the stored profiles by network name.
func (n *nmClient) saved() map[string][]dbus.ObjectPath {
	out := map[string][]dbus.ObjectPath{}
	var conns []dbus.ObjectPath
	n.bus.Object(nm, nmPath+"/Settings").Call(nm+".Settings.ListConnections", 0).Store(&conns)
	for _, c := range conns {
		var s map[string]map[string]dbus.Variant
		if n.bus.Object(nm, c).Call(nm+".Settings.Connection.GetSettings", 0).Store(&s) != nil {
			continue
		}
		if raw, ok := s["802-11-wireless"]["ssid"].Value().([]byte); ok {
			out[string(raw)] = append(out[string(raw)], c)
		}
	}
	return out
}

func (n *nmClient) current(dev dbus.ObjectPath) (ap, bool) {
	p, _ := n.prop(dev, ".Device.Wireless", "ActiveAccessPoint").(dbus.ObjectPath)
	if p == "" || p == "/" {
		return ap{}, false
	}
	return n.readAP(p), true
}

func (n *nmClient) list(dev dbus.ObjectPath) []Network {
	saved := n.saved()
	cur, _ := n.current(dev)
	seen := map[string]bool{}
	out := []Network{}
	for _, a := range n.aps(dev) {
		if seen[a.ssid] {
			continue
		}
		seen[a.ssid] = true
		out = append(out, Network{a.ssid, a.signal, a.security, len(saved[a.ssid]) > 0, a.ssid == cur.ssid})
	}
	return out
}

func denied(err error) bool {
	var e dbus.Error
	return errors.As(err, &e) && (strings.Contains(e.Name, "PermissionDenied") || strings.Contains(e.Name, "AccessDenied") || strings.Contains(e.Name, "NotAuthorized"))
}

var errDenied = errors.New("not allowed without root")

// WifiRequest is also what the root helper reads from standard input.
type WifiRequest struct {
	SSID   string `json:"ssid"`
	PSK    string `json:"psk"`
	Hidden bool   `json:"hidden"`
}

// JoinWifi connects and waits for the result. It returns errDenied if polkit refuses.
func JoinWifi(ctx context.Context, r WifiRequest) error {
	n, err := newNM()
	if err != nil {
		return err
	}
	dev, err := n.wifiDevice()
	if err != nil {
		return err
	}
	saved := n.saved()[r.SSID]
	var target *ap
	for _, a := range n.aps(dev) {
		if a.ssid == r.SSID {
			target = &a
			break
		}
	}
	if target == nil && !r.Hidden && len(saved) == 0 {
		return Errf("wifi_failed", "%q is not in range. The Cardputer Zero only sees 2.4 GHz networks.", r.SSID)
	}
	// The reason of a failure is only in the signal: the property is reset right after.
	match := []dbus.MatchOption{dbus.WithMatchObjectPath(dev), dbus.WithMatchInterface(nm + ".Device"), dbus.WithMatchMember("StateChanged")}
	signals := make(chan *dbus.Signal, 32)
	n.bus.AddMatchSignal(match...)
	n.bus.Signal(signals)
	defer n.bus.RemoveMatchSignal(match...)
	defer n.bus.RemoveSignal(signals)
	reason := uint32(0)
	drain := func() {
		for {
			select {
			case s := <-signals:
				if s != nil && s.Path == dev && len(s.Body) == 3 && s.Body[0] == uint32(120) {
					reason, _ = s.Body[2].(uint32)
				}
			default:
				return
			}
		}
	}
	root := n.bus.Object(nm, nmPath)
	var active, profile dbus.ObjectPath
	reuse := r.PSK == "" && len(saved) > 0
	if reuse {
		err = root.Call(nm+".ActivateConnection", 0, saved[0], dev, dbus.ObjectPath("/")).Store(&active)
	} else {
		sec := "wpa"
		if target != nil {
			sec = target.security
		} else if r.PSK == "" {
			sec = "open"
		}
		s := map[string]map[string]dbus.Variant{
			"connection":      {"id": dbus.MakeVariant(r.SSID), "type": dbus.MakeVariant("802-11-wireless"), "autoconnect": dbus.MakeVariant(true)},
			"802-11-wireless": {"ssid": dbus.MakeVariant([]byte(r.SSID)), "hidden": dbus.MakeVariant(r.Hidden)},
			"ipv4":            {"method": dbus.MakeVariant("auto")},
			"ipv6":            {"method": dbus.MakeVariant("auto")},
		}
		switch sec {
		case "open":
		case "wpa", "sae":
			if r.PSK == "" {
				return Errf("wrong_wifi_password", "%q needs a password.", r.SSID)
			}
			if sec == "wpa" && (len(r.PSK) < 8 || len(r.PSK) > 64) {
				return Errf("wrong_wifi_password", "A Wi-Fi password has 8 to 63 characters.")
			}
			mgmt := map[string]string{"wpa": "wpa-psk", "sae": "sae"}[sec]
			s["802-11-wireless-security"] = map[string]dbus.Variant{"key-mgmt": dbus.MakeVariant(mgmt), "psk": dbus.MakeVariant(r.PSK)}
		default:
			return Errf("unsupported", "%s networks are not supported. Set this one up on the device.", sec)
		}
		err = root.Call(nm+".AddAndActivateConnection", 0, s, dev, dbus.ObjectPath("/")).Store(&profile, &active)
	}
	if err != nil {
		if denied(err) {
			return errDenied
		}
		return Errf("wifi_failed", "%v", err)
	}
	drop := func(p dbus.ObjectPath) { n.bus.Object(nm, p).Call(nm+".Settings.Connection.Delete", 0) }
	for i := 0; i < 180; i++ {
		select {
		case <-ctx.Done():
			i = 180
		case <-time.After(250 * time.Millisecond):
		}
		state, ok := n.prop(active, ".Connection.Active", "State").(uint32)
		if ok && state == 2 {
			if !reuse {
				for _, old := range saved {
					drop(old)
				}
			}
			return nil
		}
		if ok && state < 3 && i < 180 {
			continue
		}
		time.Sleep(200 * time.Millisecond)
		drain()
		if !reuse {
			drop(profile)
		}
		// 7 no secrets, 8 to 11 the supplicant gave up
		if reason >= 7 && reason <= 11 && target != nil && target.security != "open" {
			return Errf("wrong_wifi_password", "%q did not accept the password.", r.SSID)
		}
		return Errf("wifi_failed", "Could not join %q (reason %d).", r.SSID, reason)
	}
	if !reuse {
		drop(profile)
	}
	return Errf("wifi_failed", "Joining %q took too long.", r.SSID)
}
