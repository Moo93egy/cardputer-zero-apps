package main

import (
	"net"
	"os"
	"path/filepath"
	"strconv"

	"golang.org/x/sys/unix"
)

const dataDir = "/var/lib/zerolink"

// screenSocket is where the app on the screen reaches the service. For the installed service systemd listens
// there (zerolink.socket), and starts it when the app is opened.
func screenSocket(dir string) string {
	if dir == dataDir {
		return "/run/zerolink.sock"
	}
	return filepath.Join(dir, "screen.sock")
}

// listenScreen returns the socket that systemd made, or a new one. waiting is true when somebody has connected to
// it, which means that the app was opened.
func listenScreen(path string) (l net.Listener, waiting bool, err error) {
	if pid, _ := strconv.Atoi(os.Getenv("LISTEN_PID")); pid == os.Getpid() && os.Getenv("LISTEN_FDS") == "1" {
		os.Unsetenv("LISTEN_PID")
		os.Unsetenv("LISTEN_FDS")
		const fd = 3 // the first one, by sd_listen_fds(3)
		unix.CloseOnExec(fd)
		p := []unix.PollFd{{Fd: fd, Events: unix.POLLIN}}
		n, _ := unix.Poll(p, 0)
		f := os.NewFile(fd, "zerolink.socket")
		defer f.Close()
		l, err = net.FileListener(f)
		return l, n > 0, err
	}
	os.Remove(path)
	l, err = net.Listen("unix", path)
	if err == nil {
		os.Chmod(path, 0o600)
	}
	return l, false, err
}
