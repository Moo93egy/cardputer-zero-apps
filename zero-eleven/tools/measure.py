#!/usr/bin/env python3
"""Measures on the Zero how hard Zero Eleven or ZeroKick works it: speed, graphics chip, graphics memory, processor.

    sudo python3 measure.py [seconds] [name]

With a name it prints one line only, for compare.sh.

Start it from another terminal, for example over ssh, then start a game and play. Works with the installed games as they
are. It only reads what the kernel reports, through a trace of its own that it removes again.
"""
import glob
import os
import re
import select
import subprocess
import sys
import time
from collections import deque

GAMES = ("zeroeleven", "zerokick")
TRACE = "/sys/kernel/tracing"
OWN = TRACE + "/instances/zero_measure"
EVENTS = ("vc4/vc4_submit_cl_ioctl", "vc4/vc4_submit_cl", "vc4/vc4_bcl_end_irq", "vc4/vc4_rcl_end_irq")
SLEEPS = ("syscalls/sys_enter_clock_nanosleep", "syscalls/sys_exit_clock_nanosleep")
LINE = re.compile(r"^\s*(.+)-(\d+)\s+(?:\([^)]*\)\s+)?\[\d+\]\s+\S+\s+(\d+\.\d+): (\w+)(.*)$")


def read(path, default=""):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return default


def write(path, text):
    try:
        with open(path, "w") as f:
            f.write(text)
        return True
    except OSError:
        return False


def find_game():
    for path in glob.glob("/proc/[0-9]*/comm"):
        name = read(path).strip()
        if name in GAMES:
            return int(path.split("/")[2]), name
    return None


class Work:
    """Adds up the lines of the kernel's trace."""

    def __init__(self, pid, name):
        self.pid, self.name = pid, name
        self.first = self.last = None
        self.running = {}     # (job, "bin" or "render"): it is on the chip
        self.waiting = deque()  # programs that handed over a job which has not started yet: (time, name)
        self.owner = {}
        self.newest = -1
        self.busy, self.mine = 0.0, 0.0
        self.since = None
        self.asleep = None    # when the game last went to sleep, once per picture
        self.pictures, self.work = [], []
        self.awake = None
        self.lost = 0
        self.chip, self.mine_then = [], 0.0  # the chip's time for each picture

    def move_to(self, t):
        if self.first is None:
            self.first = t
        if self.since is not None and t > self.since:
            self.busy += t - self.since
            if any(self.owner.get(job) == self.name for job, _ in self.running):
                self.mine += t - self.since
        self.last = t if self.last is None else max(self.last, t)
        self.since = t

    def line(self, text):
        if "LOST" in text:
            self.lost += 1
            self.running.clear()
            self.since = None
            return
        m = LINE.match(text)
        if not m:
            return
        name, pid, t, event, rest = m[1], int(m[2]), float(m[3]), m[4], m[5]
        self.move_to(t)
        if event == "vc4_submit_cl_ioctl":
            self.waiting.append((t, name))
        elif event == "vc4_submit_cl":
            job = int(re.search(r"seqno=(\d+)", rest)[1])
            if job > self.newest:
                self.newest = job
                while len(self.waiting) > 1 and t - self.waiting[0][0] > 0.2:
                    self.waiting.popleft()
                if self.waiting:
                    self.owner[job] = self.waiting.popleft()[1]
                self.owner.pop(job - 200, None)
            self.running[job, "render" if "RCL" in rest else "bin"] = t
        elif event in ("vc4_bcl_end_irq", "vc4_rcl_end_irq"):
            job = int(re.search(r"seqno=(\d+)", rest)[1])
            self.running.pop((job, "bin" if "bcl" in event else "render"), None)
        elif event == "sys_clock_nanosleep" and pid == self.pid:
            if "->" in rest:
                self.awake = t
            else:
                if self.asleep is not None:
                    self.pictures.append(t - self.asleep)
                    self.chip.append(self.mine - self.mine_then)
                self.mine_then = self.mine
                if self.awake is not None:
                    self.work.append(t - self.awake)
                self.asleep = t
        if not self.running:
            self.since = None

    def seconds(self):
        return (self.last or 0) - (self.first or 0)


def start_trace(pid):
    if not os.path.isdir(TRACE + "/events"):
        subprocess.run(["mount", "-t", "tracefs", "tracefs", TRACE], stderr=subprocess.DEVNULL)
    try:
        os.makedirs(OWN, exist_ok=True)
    except OSError:
        return None, False, False
    write(OWN + "/trace_clock", "mono")
    write(OWN + "/buffer_size_kb", "1024")
    chip = all([write(f"{OWN}/events/{e}/enable", "1") for e in EVENTS])
    for e in SLEEPS:
        write(f"{OWN}/events/{e}/filter", f"common_pid == {pid}")
    sleeps = all([write(f"{OWN}/events/{e}/enable", "1") for e in SLEEPS])
    try:
        return os.open(OWN + "/trace_pipe", os.O_RDONLY | os.O_NONBLOCK), chip, sleeps
    except OSError:
        return None, False, False


def stop_trace(pipe):
    if pipe is not None:
        os.close(pipe)
    if os.path.isdir(OWN):
        write(OWN + "/events/enable", "0")
        try:
            os.rmdir(OWN)
        except OSError:
            pass


def graphics_memory():
    """MB in use, by kind; None if the kernel does not tell."""
    for path in glob.glob("/sys/kernel/debug/dri/*/bo_stats"):
        found = re.findall(r"^\s*(.+?):\s*(\d+)kb BOs", read(path), re.M)
        if found:
            return {k: int(v) / 1024 for k, v in found if "purged" not in k and k != "userspace BO cache"}
    return None


def meminfo(key):
    m = re.search(rf"^{key}:\s*(\d+)", read("/proc/meminfo"), re.M)
    return int(m[1]) / 1024 if m else 0


def processor(pid):
    parts = read(f"/proc/{pid}/stat").rsplit(")", 1)
    return sum(map(int, parts[1].split()[11:13])) / os.sysconf("SC_CLK_TCK") if len(parts) == 2 else None


def tool(*args):
    try:
        return subprocess.run(["vcgencmd", *args], capture_output=True, text=True).stdout.strip().split("=")[-1]
    except OSError:
        return "?"


def report(name, work, chip, sleeps, before, most, cpu, spent):
    total = meminfo("CmaTotal")
    hdmi = any(read(p).strip() == "connected" for p in glob.glob("/sys/class/drm/*HDMI*/status"))
    print(f"\n=== {name}, {spent:.0f} s, HDMI {'connected' if hdmi else 'not connected'} ===")
    span = work.seconds()
    if sleeps and work.pictures:
        steps = sorted(work.pictures)
        slow = sum(p > .025 for p in steps)
        print(f"Speed            {len(steps) / sum(steps):.1f} pictures/s (60 is the most), {100 * slow / len(steps):.1f}% came late, the slowest took {steps[-1] * 1e3:.0f} ms")
        if work.work:
            each = sorted(work.work)
            wait = ", waiting for the monitor included" if hdmi else ""
            print(f"Per picture      {1e3 * sum(each) / len(each):.1f} ms{wait}, 1 in 100 takes more than {1e3 * each[len(each) * 99 // 100]:.1f} ms")
    else:
        print("Speed            this kernel does not tell")
    if chip and span > 0:
        print(f"Graphics chip    busy {100 * work.busy / span:.0f}% of the time, {100 * work.mine / span:.0f}% with the game")
        if work.pictures:
            print(f"                 {1e3 * work.mine / len(work.pictures):.1f} ms per picture of the 16.7 ms there are")
    else:
        print("Graphics chip    this kernel does not tell")
    if most:
        used = sum(most.values())
        line = f"Graphics memory  {used:.1f} of {total:.0f} MB at most"
        if before:
            line += f", {sum(before.values()):.1f} MB of it before the game"
        print(line)
        print("                 " + ", ".join(f"{k} {v:.1f}" for k, v in sorted(most.items(), key=lambda kv: -kv[1])))
    else:
        print(f"Graphics memory  {total - meminfo('CmaFree'):.0f} of {total:.0f} MB taken now, other uses included")
    if cpu is not None and spent > 0:
        print(f"Processor        {100 * cpu / spent:.0f}% of one core, there are {os.cpu_count()}")
    print(f"Temperature      {tool('measure_temp')}, power and heat warnings {tool('get_throttled')} (0x0: none)")
    if work.lost:
        print(f"                 {work.lost} gaps in the kernel's report")


def desktop():
    for path in glob.glob("/proc/[0-9]*/comm"):
        if read(path).strip() == "labwc":
            return int(path.split("/")[2])
    return None


def short(name, work, most, cpu, spent, other):
    if not work.pictures or not work.chip:
        print(f"{name:<18} the kernel told nothing")
        return
    steps, chip = work.pictures, sorted(work.chip)
    share = lambda v: f"{100 * v / spent:3.0f}%" if v is not None and spent else "  ?"
    print(f"{name:<18}{len(steps) / sum(steps):5.1f} pictures/s  chip {1e3 * sum(chip) / len(chip):5.1f} ms, 1 in 20 over {1e3 * chip[len(chip) * 19 // 20]:5.1f} ms"
          f"  late {100 * sum(p > .025 for p in steps) / len(steps):4.1f}%  memory {sum(most.values()):4.1f} MB  processor {share(cpu)}, desktop {share(other)}")


def main():
    try:
        measure()
    except KeyboardInterrupt:
        stop_trace(None)


def measure():
    if os.geteuid() != 0:
        sys.exit("Please start it with sudo: only root may see what the graphics chip does.")
    length = float(sys.argv[1]) if len(sys.argv) > 1 else 90
    label = sys.argv[2] if len(sys.argv) > 2 else None
    before, game = None, find_game()
    if not game:
        before = graphics_memory()
        print("Now start Zero Eleven or ZeroKick and go into a match.", flush=True)
        while not game:
            time.sleep(.5)
            game = find_game()
    pid, name = game
    if not label:
        print(f"Found {name}. Play a match, I measure for {length:.0f} seconds after a short start.", flush=True)
    time.sleep(20 if before is not None else 1)  # through the menus
    pipe, chip, sleeps = start_trace(pid)
    work, rest, most = Work(pid, name), b"", {}
    begin, told, looked = time.monotonic(), 0, 0
    cpu_at = cpu = processor(pid)
    desk = desktop()
    desk_at = processor(desk) if desk else None
    try:
        while (now := time.monotonic()) - begin < length and cpu is not None:
            if pipe is None:
                time.sleep(.5)
            elif select.select([pipe], [], [], .5)[0]:
                try:
                    rest += os.read(pipe, 1 << 16)
                except BlockingIOError:
                    pass
                *lines, rest = rest.split(b"\n")
                for text in lines:
                    work.line(text.decode(errors="replace"))
                time.sleep(.05)  # many lines at once cost less
            if now - looked > 1:
                looked = now
                latest = graphics_memory() or {}
                if sum(latest.values()) > sum(most.values()):
                    most = latest
                fresh = processor(pid)
                if fresh is None:
                    print("The game was closed.")
                    break
                cpu = fresh
            if not label and now - told > 15:
                told = now
                print(f"  {max(0, length - (now - begin)):.0f} s to go", flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        stop_trace(pipe)
    if label:
        desk_now = processor(desk) if desk else None
        other = desk_now - desk_at if desk_now is not None and desk_at is not None else None
        short(label, work, most, cpu - cpu_at if cpu is not None else None, time.monotonic() - begin, other)
        return
    report(name, work, chip, sleeps, before, most, cpu - cpu_at if cpu is not None else None, time.monotonic() - begin)


if __name__ == "__main__":
    main()
