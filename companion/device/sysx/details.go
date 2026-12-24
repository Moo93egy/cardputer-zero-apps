package sysx

import (
	"bufio"
	"os"
	"path/filepath"
	"runtime"
	"sort"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"
)

// cpuMeter compares the counters of the kernel with the ones of the last question.
type cpuMeter struct {
	mu          sync.Mutex
	at          time.Time
	total, idle int64
	last        int
}

func cpuTimes(stat string) (total, idle int64) {
	line, _, _ := strings.Cut(stat, "\n")
	for i, f := range strings.Fields(line) {
		n, err := strconv.ParseInt(f, 10, 64)
		if err != nil || i > 8 { // guest time is already part of user time
			continue
		}
		total += n
		if i == 4 || i == 5 { // idle and waiting for the disk
			idle += n
		}
	}
	return total, idle
}

func (c *cpuMeter) percent() int {
	c.mu.Lock()
	defer c.mu.Unlock()
	if time.Since(c.at) < time.Second {
		return c.last
	}
	if c.at.IsZero() {
		c.total, c.idle = cpuTimes(readFile("/proc/stat"))
		time.Sleep(200 * time.Millisecond)
	}
	total, idle := cpuTimes(readFile("/proc/stat"))
	c.last = -1
	if d := total - c.total; d > 0 {
		c.last = int(100 - 100*(idle-c.idle)/d)
	}
	c.at, c.total, c.idle = time.Now(), total, idle
	return c.last
}

// counter keeps the numbers of packages and apps until dpkg changes something.
type counter struct {
	mu             sync.Mutex
	at             time.Time
	packages, apps int
}

func (r *Real) Counts() (packages, apps int) {
	c := &r.counts
	c.mu.Lock()
	defer c.mu.Unlock()
	st, err := os.Stat("/var/lib/dpkg/status")
	if err != nil || st.ModTime().Equal(c.at) {
		return c.packages, c.apps
	}
	if list, err := r.Apps(); err == nil {
		c.apps = len(list)
	}
	c.packages, c.at = countInstalled("/var/lib/dpkg/status"), st.ModTime()
	return c.packages, c.apps
}

// countInstalled reads line by line, because dpkg's status file has megabytes.
func countInstalled(path string) (n int) {
	f, err := os.Open(path)
	if err != nil {
		return 0
	}
	defer f.Close()
	in := bufio.NewReader(f) // a Scanner would stop at a very long line
	for {
		line, more, err := in.ReadLine()
		if err != nil {
			return n
		}
		if string(line) == "Status: install ok installed" {
			n++
		}
		for more && err == nil {
			_, more, err = in.ReadLine()
		}
	}
}

func number(path string) int64 {
	n, _ := strconv.ParseInt(readFile(path), 10, 64)
	return n
}

func (r *Real) Details() Details {
	d := Details{Kernel: readFile("/proc/sys/kernel/osrelease"), Cores: runtime.NumCPU(), Disks: []Disk{}, Top: []Process{}}
	d.Packages, d.Apps = r.Counts()
	const freq = "/sys/devices/system/cpu/cpu0/cpufreq/"
	d.Freq, d.FreqMax = int(number(freq+"scaling_cur_freq")/1000), int(number(freq+"cpuinfo_max_freq")/1000)
	for i, f := range strings.Fields(readFile("/proc/loadavg")) {
		if i < 3 {
			d.Load[i], _ = strconv.ParseFloat(f, 64)
		}
	}
	bats, _ := filepath.Glob("/sys/class/power_supply/*/voltage_now")
	for _, b := range bats {
		if readFile(filepath.Dir(b)+"/type") == "Battery" {
			d.Volts = float64(number(b)) / 1e6
			break
		}
	}
	links, _ := filepath.Glob("/sys/class/net/wl*/statistics")
	for _, l := range links {
		d.Received += number(l + "/rx_bytes")
		d.Sent += number(l + "/tx_bytes")
	}
	d.Disks = disks(readFile("/proc/self/mounts"))
	d.Processes, d.Top = processes("/proc")
	return d
}

// disks lists the real drives once each: the system, and cards and sticks.
func disks(mounts string) []Disk {
	list := []Disk{}
	seen := map[string]bool{}
	for _, l := range strings.Split(mounts, "\n") {
		f := strings.Fields(l)
		if len(f) < 3 || seen[f[0]] || !(strings.HasPrefix(f[0], "/dev/") || f[1] == "/") || strings.HasPrefix(f[1], "/boot") ||
			strings.HasPrefix(f[0], "/dev/loop") {
			continue
		}
		seen[f[0]] = true
		path := strings.ReplaceAll(f[1], `\040`, " ")
		var fs syscall.Statfs_t
		if syscall.Statfs(path, &fs) == nil && fs.Blocks > 0 && len(list) < 8 {
			list = append(list, Disk{path, int64(fs.Blocks) * fs.Bsize, int64(fs.Bavail) * fs.Bsize})
		}
	}
	return list
}

// processes counts all of them and adds up the memory of those with the same name.
func processes(proc string) (int, []Process) {
	dirs, _ := filepath.Glob(proc + "/[0-9]*")
	sum := map[string]int64{}
	for _, d := range dirs {
		st := readFile(d + "/status")
		if rss := kb(field(st, "VmRSS:")); rss > 0 {
			sum[processName(field(st, "Name:"), readFile(d+"/cmdline"))] += rss
		}
	}
	list := []Process{}
	for n, m := range sum {
		list = append(list, Process{n, m})
	}
	sort.Slice(list, func(i, j int) bool {
		if list[i].Memory != list[j].Memory {
			return list[i].Memory > list[j].Memory
		}
		return list[i].Name < list[j].Name
	})
	return len(dirs), list[:min(len(list), 8)]
}

// processName tells scripts apart, which would all be called python3.
func processName(name, cmdline string) string {
	if !strings.HasPrefix(name, "python") && name != "node" && name != "bash" && name != "sh" {
		return name
	}
	for i, a := range strings.Split(cmdline, "\x00") {
		if i > 0 && a != "" && !strings.HasPrefix(a, "-") {
			return filepath.Base(a)
		}
	}
	return name
}
