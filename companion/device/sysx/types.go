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
	CPU       int     `json:"cpu"` // percent of all cores, -1 if unknown
	MemTotal  int64   `json:"memTotal"`
	MemFree   int64   `json:"memFree"`
	SwapTotal int64   `json:"swapTotal"`
	SwapFree  int64   `json:"swapFree"`
	DiskTotal int64   `json:"diskTotal"`
	DiskFree  int64   `json:"diskFree"`
	SSID      string  `json:"ssid"`
	Signal    int     `json:"signal"`
	IP        string  `json:"ip"`
	Port      int     `json:"port"`
}

// Details is what Status leaves out because it costs more to find out.
type Details struct {
	Kernel    string     `json:"kernel"`
	Cores     int        `json:"cores"`
	Freq      int        `json:"freq"` // MHz
	FreqMax   int        `json:"freqMax"`
	Load      [3]float64 `json:"load"`
	Processes int        `json:"processes"`
	Packages  int        `json:"packages"`
	Apps      int        `json:"apps"`
	Volts     float64    `json:"volts"` // of the battery, 0 if unknown
	Received  int64      `json:"received"`
	Sent      int64      `json:"sent"`
	Disks     []Disk     `json:"disks"`
	Top       []Process  `json:"top"` // the ones that use the most memory
}

type Disk struct {
	Path  string `json:"path"`
	Total int64  `json:"total"`
	Free  int64  `json:"free"`
}

type Process struct {
	Name   string `json:"name"`
	Memory int64  `json:"memory"`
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
	Details() Details
	// Counts is the number of installed packages, and of those with an icon in the launcher.
	Counts() (packages, apps int)
	// ScanWifi may need root to look again, but not with cached, which is content with an old list.
	ScanWifi(ctx context.Context, sudo string, cached bool) ([]Network, error)
	ConnectWifi(ctx context.Context, ssid, psk string, hidden bool, sudo string) error
	Apps() ([]App, error)
	// CheckRoot fails with need_password or wrong_password if a later step could not become root.
	CheckRoot(ctx context.Context, sudo string) error
	// KeepRoot makes CheckRoot's answer last until the same number of calls with false.
	KeepRoot(on bool)
	DebInfo(path string) (pkg, version string, err error)
	InstallDeb(ctx context.Context, path string) error
	RemovePkg(ctx context.Context, pkg string) error
	Power(ctx context.Context, action string) error
	// Download fetches url to path and reports percent. An empty sha256 is not checked. A token is for a private file at GitHub.
	Download(ctx context.Context, url, token, path, sha256 string, progress func(int)) error
}
