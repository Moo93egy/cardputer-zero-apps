package sysx

import (
	"os"
	"path/filepath"
	"testing"
)

func TestCPUTimes(t *testing.T) {
	total, idle := cpuTimes("cpu  10 20 30 400 5 6 7 8 9 10\ncpu0 1 1 1 1")
	if total != 486 || idle != 405 {
		t.Fatal(total, idle)
	}
}

func TestProcesses(t *testing.T) {
	dir := t.TempDir()
	add := func(pid, status, cmd string) {
		os.Mkdir(filepath.Join(dir, pid), 0o755)
		os.WriteFile(filepath.Join(dir, pid, "status"), []byte(status), 0o644)
		os.WriteFile(filepath.Join(dir, pid, "cmdline"), []byte(cmd), 0o644)
	}
	add("1", "Name:\tcaddy\nVmRSS:\t100 kB\n", "caddy")
	add("2", "Name:\tpython3\nVmRSS:\t300 kB\n", "/usr/bin/python3\x00-IB\x00/opt/x/server.py")
	add("3", "Name:\tcaddy\nVmRSS:\t50 kB\n", "caddy")
	add("4", "Name:\tkthreadd\n", "")
	n, top := processes(dir)
	if n != 4 || len(top) != 2 || top[0] != (Process{"server.py", 300 << 10}) || top[1] != (Process{"caddy", 150 << 10}) {
		t.Fatal(n, top)
	}
}

func TestDisks(t *testing.T) {
	d := disks("/dev/root / ext4 rw 0 0\ntmpfs /run tmpfs rw 0 0\n/dev/root /again ext4 rw 0 0\n/dev/sda1 /boot/firmware vfat rw 0 0")
	if len(d) != 1 || d[0].Path != "/" || d[0].Total <= 0 {
		t.Fatal(d)
	}
}
