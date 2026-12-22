// Package sysx talks to the operating system: status, Wi-Fi, packages and power.
package sysx

import (
	"context"
	"fmt"
)

type Status struct {
	ID        string  `json:"id"`
	Name      string  `json:"name"`
	Version   string  `json:"version"`
	Model     string  `json:"model"`
	OS        string  `json:"os"`
	Uptime    int64   `json:"uptime"`
	Battery   int     `json:"battery"`
	Charging  bool    `json:"charging"`
	Temp      float64 `json:"temp"`
	MemTotal  int64   `json:"memTotal"`
	MemFree   int64   `json:"memFree"`
	DiskTotal int64   `json:"diskTotal"`
	DiskFree  int64   `json:"diskFree"`
	SSID      string  `json:"ssid"`
	Signal    int     `json:"signal"`
	IP        string  `json:"ip"`
	Port      int     `json:"port"`
}

type Network struct {
	SSID     string `json:"ssid"`
	Signal   int    `json:"signal"`
	Security string `json:"security"`
	Saved    bool   `json:"saved"`
	Active   bool   `json:"active"`
}

type App struct {
	Pkg       string `json:"pkg"`
	Version   string `json:"version"`
	Title     string `json:"title"`
	Removable bool   `json:"removable"`
}

// Error is sent to the phone as is.
type Error struct {
	Code string `json:"code"`
	Msg  string `json:"msg"`
}

func (e *Error) Error() string { return e.Code + ": " + e.Msg }

func Errf(code, format string, a ...any) *Error {
	return &Error{code, fmt.Sprintf(format, a...)}
}

// System is the real device, or a mock for developing the phone app without one.
type System interface {
	Status() Status
	ScanWifi(ctx context.Context) ([]Network, error)
	ConnectWifi(ctx context.Context, ssid, psk string, hidden bool, sudo string) error
	Apps() ([]App, error)
	// CheckRoot fails with need_password or wrong_password if a later step could not become root.
	CheckRoot(ctx context.Context, sudo string) error
	// KeepRoot makes CheckRoot's answer last until the same number of calls with false.
	KeepRoot(on bool)
	InstallDeb(ctx context.Context, path string) error
	RemovePkg(ctx context.Context, pkg string) error
	Power(ctx context.Context, action string) error
	// Download fetches url to path and reports percent.
	Download(ctx context.Context, url, path, sha256 string, progress func(int)) error
}
