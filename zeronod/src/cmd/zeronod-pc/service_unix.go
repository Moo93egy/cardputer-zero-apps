//go:build !windows

package main

import (
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"syscall"
)

const unit = "zeronod-pc.service"

func unitFile() string {
	h, _ := os.UserHomeDir()
	return filepath.Join(h, ".config", "systemd", "user", unit)
}

func hasSystemd() bool { return exec.Command("systemctl", "--user", "show-environment").Run() == nil }

func autostart(on bool) error {
	if !on {
		if _, err := os.Stat(unitFile()); err != nil {
			return nil
		}
		exec.Command("systemctl", "--user", "disable", "--now", unit).Run()
		return os.Remove(unitFile())
	}
	if !hasSystemd() {
		return errors.New("this system has no systemd user services")
	}
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	if err := os.MkdirAll(filepath.Dir(unitFile()), 0o755); err != nil {
		return err
	}
	// PATH lets Claude Code find the same tools as in the terminal that ran "pair".
	text := fmt.Sprintf("[Unit]\nDescription=ZeroNod helper for Claude Code\n\n[Service]\nExecStart=%q run\nEnvironment=%q\nRestart=on-failure\nRestartSec=10\n\n[Install]\nWantedBy=default.target\n",
		exe, "PATH="+os.Getenv("PATH"))
	if err := os.WriteFile(unitFile(), []byte(text), 0o644); err != nil {
		return err
	}
	exec.Command("systemctl", "--user", "daemon-reload").Run()
	return exec.Command("systemctl", "--user", "enable", unit).Run()
}

func background() error {
	if _, err := os.Stat(unitFile()); err == nil && hasSystemd() {
		return exec.Command("systemctl", "--user", "restart", unit).Run()
	}
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	c := exec.Command(exe, "background")
	c.SysProcAttr = &syscall.SysProcAttr{Setsid: true}
	return c.Start()
}
