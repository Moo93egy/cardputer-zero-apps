package main

import (
	"os"
	"os/exec"
	"syscall"
)

const runKey = `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`

func reg(args ...string) error { return exec.Command("reg", args...).Run() }

func autostart(on bool) error {
	if !on {
		if reg("query", runKey, "/v", "ZeroNod") != nil {
			return nil
		}
		return reg("delete", runKey, "/v", "ZeroNod", "/f")
	}
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	return reg("add", runKey, "/v", "ZeroNod", "/t", "REG_SZ", "/d", `"`+exe+`" start`, "/f")
}

func background() error {
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	c := exec.Command(exe, "background")
	c.SysProcAttr = &syscall.SysProcAttr{HideWindow: true, CreationFlags: 0x08000000} // no console window
	return c.Start()
}
