package main

import (
	"net/url"
	"os"
	"testing"
	"time"

	"zerolink/secure"
)

// TestRadio is the phone in test-radio/run.sh: it pairs over Bluetooth, brings the device
// onto Wi-Fi, and installs packages over Wi-Fi.
func TestRadio(t *testing.T) {
	link := os.Getenv("ZEROLINK_RADIO")
	if link == "" {
		t.Skip("only in test-radio/run.sh")
	}
	const bluetooth, sudo = "127.0.0.1:9637", "radio-test"
	u, err := url.Parse(link)
	if err != nil {
		t.Fatal(err)
	}
	connect := func(addr, id string, key []byte) *phoneClient {
		t.Helper()
		p, err := dialFor(t, addr, id, key, 60*time.Second)
		if err != nil {
			t.Fatal(err)
		}
		return p
	}
	secret, _ := secure.B64.DecodeString(u.Query().Get("s"))
	p := connect(bluetooth, "pair", secret)
	r := p.ok("pair", map[string]any{"name": "Virtual phone"})
	p.conn.Close()
	t.Log("paired over Bluetooth")
	time.Sleep(2 * time.Second)
	id := r["phone"].(string)
	key, _ := secure.B64.DecodeString(r["key"].(string))

	p = connect(bluetooth, id, key)
	t.Log("status:", p.ok("status", nil))
	p.want("needs_wifi", "upload.begin", map[string]any{"name": "x", "size": 1, "kind": "file"})
	found := false
	for i := 0; i < 5 && !found; i++ {
		r, code := p.call("wifi.scan", nil)
		if code == "need_password" { // not allowed to look again, and the last list is old
			t.Log("scanning with sudo")
			p.ok("wifi.scan", map[string]any{"cached": true})
			r = p.ok("wifi.scan", map[string]any{"sudo": sudo})
		} else if code != "" {
			t.Fatal("scan:", code)
		}
		for _, n := range r["networks"].([]any) {
			m := n.(map[string]any)
			t.Log("network:", m)
			found = found || m["ssid"] == "Radio test" && m["security"] == "wpa"
		}
	}
	if !found {
		t.Fatal("the network was not found")
	}
	join := func(psk, sudo string) (map[string]any, string) {
		return p.call("wifi.connect", map[string]any{"ssid": "Radio test", "psk": psk, "sudo": sudo})
	}
	_, code := join("wrong password", "")
	t.Log("without sudo:", code)
	if code == "need_password" {
		if _, code = join("wrong password", "nope"); code != "wrong_password" {
			t.Fatal("wrong sudo password:", code)
		}
		_, code = join("wrong password", sudo)
	}
	if code != "wrong_wifi_password" {
		t.Fatal("wrong Wi-Fi password:", code)
	}
	r, code = join("correct horse", sudo)
	if code != "" {
		t.Fatal("join:", code)
	}
	joined := time.Now()
	t.Log("on Wi-Fi:", r)
	st := p.ok("status", nil)
	if st["ssid"] != "Radio test" {
		t.Fatal("status after joining:", st)
	}
	p.conn.Close()

	p = connect("127.0.0.1:8637", id, key)
	// Both are sent at once: the installer of the first never ends and must not block the second.
	hang, err := os.ReadFile("/tmp/zl-hang.deb")
	if err != nil {
		t.Fatal(err)
	}
	if _, code = p.upload("deb", "zl-hang.deb", hang, sudo); code != "" {
		t.Fatal("upload:", code)
	}
	deb, err := os.ReadFile("/tmp/zl-hello.deb")
	if err != nil {
		t.Fatal(err)
	}
	r, code = p.upload("deb", "zl-hello.deb", deb, sudo)
	if code != "" {
		t.Fatal("upload:", code)
	}
	t.Log("install:", r)
	finish := func() {
		t.Helper()
		for end := time.Now().Add(90 * time.Second); time.Now().Before(end); time.Sleep(time.Second) {
			jobs := p.ok("jobs", nil)["jobs"].([]any)
			j := jobs[len(jobs)-1].(map[string]any)
			if j["state"] == "done" {
				return
			}
			if j["state"] == "failed" {
				t.Fatal("job failed:", j["error"])
			}
		}
		t.Fatal("the job took too long")
	}
	finish()
	jobs := p.ok("jobs", nil)["jobs"].([]any)
	t.Log("the hanging installer:", jobs[0])
	if jobs[0].(map[string]any)["state"] != "failed" {
		t.Fatal("the hanging installer was not stopped")
	}
	installed := false
	for _, a := range p.ok("apps.list", nil)["apps"].([]any) {
		m := a.(map[string]any)
		installed = installed || m["pkg"] == "zl-hello"
	}
	if !installed {
		t.Fatal("zl-hello is not listed")
	}
	// Neither a request nor an install may remove another app. run.sh checks that zl-hello is still there.
	p.want("unsupported", "apps.remove", map[string]any{"pkg": "zl-hello", "sudo": sudo})
	rival, err := os.ReadFile("/tmp/zl-rival.deb")
	if err != nil {
		t.Fatal(err)
	}
	if _, code = p.upload("deb", "zl-rival.deb", rival, ""); code != "" { // the password is still remembered
		t.Fatal("upload:", code)
	}
	for end := time.Now().Add(90 * time.Second); ; time.Sleep(time.Second) {
		jobs = p.ok("jobs", nil)["jobs"].([]any)
		j := jobs[len(jobs)-1].(map[string]any)
		if j["pkg"] == "zl-rival" && j["state"] == "failed" {
			t.Log("the app in conflict:", j["error"])
			break
		}
		if j["state"] == "done" || time.Now().After(end) {
			t.Fatal("an app in conflict was not refused:", j)
		}
	}
	time.Sleep(time.Until(joined.Add(65 * time.Second))) // a list older than a minute is refreshed
	found = false
	for _, n := range p.ok("wifi.scan", nil)["networks"].([]any) {
		m := n.(map[string]any)
		found = found || m["ssid"] == "Radio test" && m["active"] == true && m["saved"] == true
	}
	if !found {
		t.Fatal("the network in use is not listed")
	}
}
