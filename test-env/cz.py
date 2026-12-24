#!/usr/bin/env python3
"""Cardputer Zero test VM: boot, install .debs, drive the keyboard, take screenshots.

The VM is QEMU's arm64 `virt` machine running the Cardputer Zero OS root
filesystem (official image or a stand-in) with:
  * a 320x170 virtio-gpu screen that shows up in the guest as /dev/fb0,
  * a virtio keyboard that shows up as /dev/input/event* (same Linux key codes
    the device's built-in keyboard sends),
  * optional virtio sound captured to a .wav file,
  * SSH on a localhost port, QMP for keys and screenshots.

Only the Python standard library is used. Run `cz.py --help` for commands.
Paths default to test-env/.cache (override with CZ_CACHE).
"""
import argparse
import json
import os
import re
import shlex
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
CACHE = Path(os.environ.get("CZ_CACHE", HERE / ".cache"))
STATE = CACHE / "run"
LCD_W, LCD_H = 320, 170

# Friendly names -> QEMU qcodes for keys whose names differ.
KEY_ALIASES = {
    "enter": "ret", "return": "ret", "esc": "esc", "escape": "esc",
    "backspace": "backspace", "del": "delete", "space": "spc", " ": "spc",
    "up": "up", "down": "down", "left": "left", "right": "right",
    "tab": "tab", "ctrl": "ctrl", "alt": "alt", "shift": "shift",
    "-": "minus", "=": "equal", "[": "bracket_left", "]": "bracket_right",
    ";": "semicolon", "'": "apostrophe", "`": "grave_accent", "\\": "backslash",
    ",": "comma", ".": "dot", "/": "slash",
}
SHIFTED = {'!': '1', '@': '2', '#': '3', '$': '4', '%': '5', '^': '6', '&': '7',
           '*': '8', '(': '9', ')': '0', '_': 'minus', '+': 'equal', '{': 'bracket_left',
           '}': 'bracket_right', ':': 'semicolon', '"': 'apostrophe', '~': 'grave_accent',
           '|': 'backslash', '<': 'comma', '>': 'dot', '?': 'slash'}


def log(msg):
    print(f"[cz] {msg}", file=sys.stderr, flush=True)


# --------------------------------------------------------------------------- state

def state():
    p = STATE / "vm.json"
    if not p.exists():
        sys.exit("VM is not running (run `cz.py boot` first)")
    return json.loads(p.read_text())


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


# --------------------------------------------------------------------------- QMP

class QMP:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=30)
        self.f = self.sock.makefile("rwb")
        self._read()  # greeting
        self.cmd("qmp_capabilities")

    def _read(self):
        while True:
            line = self.f.readline()
            if not line:
                raise RuntimeError("QMP connection closed")
            msg = json.loads(line)
            if "event" not in msg:
                return msg

    def cmd(self, name, **args):
        self.f.write(json.dumps({"execute": name, "arguments": args}).encode() + b"\n")
        self.f.flush()
        msg = self._read()
        if "error" in msg:
            raise RuntimeError(f"QMP {name}: {msg['error']}")
        return msg.get("return")

    def close(self):
        # The file object keeps the connection open, and QEMU serves only one at a time.
        self.f.close()
        self.sock.close()


def qmp():
    return QMP(state()["qmp_port"])


# --------------------------------------------------------------------------- SSH

def ssh_base(st):
    return ["ssh", "-q", "-i", st["ssh_key"], "-p", str(st["ssh_port"]),
            "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
            "-o", "ConnectTimeout=5", "-o", "LogLevel=ERROR", "root@127.0.0.1"]


def ssh(cmd, check=True, capture=False, timeout=None):
    st = state()
    r = subprocess.run(ssh_base(st) + [cmd], text=True, timeout=timeout,
                       capture_output=capture)
    if check and r.returncode != 0:
        raise SystemExit(f"guest command failed ({r.returncode}): {cmd}\n{r.stderr or ''}")
    return r


def scp_to(local, remote):
    st = state()
    subprocess.run(["scp", "-q", "-i", st["ssh_key"], "-P", str(st["ssh_port"]),
                    "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
                    "-o", "LogLevel=ERROR", str(local), f"root@127.0.0.1:{remote}"], check=True)


def scp_from(remote, local):
    st = state()
    subprocess.run(["scp", "-q", "-i", st["ssh_key"], "-P", str(st["ssh_port"]),
                    "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
                    "-o", "LogLevel=ERROR", f"root@127.0.0.1:{remote}", str(local)], check=False)


# --------------------------------------------------------------------------- commands

def cmd_boot(a):
    image = Path(a.image or CACHE / "image.qcow2")
    kdir = Path(a.kernel or CACHE / "boot")
    for p in (image, kdir / "vmlinuz", kdir / "initrd.img", kdir / "id_ed25519"):
        if not p.exists():
            sys.exit(f"missing {p} (run test-env/setup.sh first)")
    if (STATE / "vm.json").exists():
        try:
            qmp().close()
            sys.exit("a VM is already running (cz.py stop)")
        except Exception:
            pass
    STATE.mkdir(parents=True, exist_ok=True)
    overlay = STATE / "overlay.qcow2"
    overlay.unlink(missing_ok=True)
    subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-F", "qcow2",
                    "-b", str(image.resolve()), str(overlay)], check=True)
    ssh_port, qmp_port = a.ssh_port or free_port(), free_port()
    append = (f"console=ttyAMA0 cz.root={a.root} rootwait "
              "vt.global_cursor_default=0 consoleblank=0 loglevel=3 systemd.show_status=0 "
              f"net.ifnames=0")
    argv = [
        a.qemu, "-M", "virt", "-cpu", a.cpu, "-smp", str(a.smp), "-m", a.mem,
        "-kernel", str(kdir / "vmlinuz"), "-initrd", str(kdir / "initrd.img"),
        "-append", append,
        "-drive", f"if=none,id=hd,format=qcow2,file={overlay}",
        "-device", "virtio-blk-pci,drive=hd",
        "-device", f"virtio-gpu-pci,edid=off,xres={LCD_W},yres={LCD_H}",
        "-device", "virtio-keyboard-pci",
        "-device", "virtio-rng-pci",
        "-device", "qemu-xhci,id=usb",  # tests plug USB drives into it, see zlc/vm-test.sh
        "-netdev", f"user,id=net0,hostfwd=tcp:127.0.0.1:{ssh_port}-:22",
        "-device", "virtio-net-pci,netdev=net0",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server=on,wait=off",
        "-serial", f"file:{STATE / 'serial.log'}",
        "-monitor", "none",
    ]
    if a.accel:
        argv += ["-accel", a.accel]
    argv += ["-display", a.display] if a.display else ["-display", "none"]
    if not a.no_audio:
        argv += ["-audiodev", f"wav,id=snd0,path={STATE / 'audio.wav'}",
                 "-device", "virtio-sound-pci,audiodev=snd0"]
    (STATE / "serial.log").unlink(missing_ok=True)
    log("starting QEMU: " + " ".join(shlex.quote(x) for x in argv))
    proc = subprocess.Popen(argv, stdout=open(STATE / "qemu.log", "w"),
                            stderr=subprocess.STDOUT, start_new_session=True)
    st = {"pid": proc.pid, "ssh_port": ssh_port, "qmp_port": qmp_port,
          "ssh_key": str((kdir / "id_ed25519").resolve()), "started": time.time()}
    (STATE / "vm.json").write_text(json.dumps(st))
    deadline = time.time() + a.timeout
    log(f"waiting up to {a.timeout}s for SSH on 127.0.0.1:{ssh_port} (TCG emulation is slow)")
    while time.time() < deadline:
        if proc.poll() is not None:
            sys.exit("QEMU exited:\n" + (STATE / "qemu.log").read_text())
        r = subprocess.run(ssh_base(st) + ["true"], capture_output=True)
        if r.returncode == 0:
            log(f"VM is up after {int(time.time() - st['started'])}s")
            info = ssh("cat /sys/class/graphics/fb0/virtual_size /sys/class/graphics/fb0/bits_per_pixel"
                       " 2>/dev/null; . /etc/os-release; echo $PRETTY_NAME", capture=True, check=False)
            log("guest: " + " | ".join(info.stdout.split("\n")).strip(" |"))
            return
        time.sleep(3)
    sys.exit(f"timed out waiting for the VM; see {STATE / 'serial.log'}")


def cmd_stop(a):
    p = STATE / "vm.json"
    if not p.exists():
        return
    st = json.loads(p.read_text())
    try:
        q = qmp(); q.cmd("quit"); q.close()
    except Exception:
        try:
            os.kill(st["pid"], 9)
        except Exception:
            pass
    p.unlink(missing_ok=True)
    log("VM stopped")


def cmd_ssh(a):
    st = state()
    os.execvp("ssh", ssh_base(st) + a.command)


def desktop_entries(pkg):
    out = ssh(f"dpkg -L {shlex.quote(pkg)} | grep -E '/APPLaunch/applications/.*\\.desktop$' || true",
              capture=True).stdout.split()
    return out


def parse_desktop(text):
    fields = {}
    for line in text.splitlines():
        line = line.strip()
        if not line or line[0] in "#;[" or "=" not in line:
            continue
        k, _, v = line.partition("=")
        fields[k.strip()] = v.strip()
    return fields


def cmd_install(a):
    deb = Path(a.deb)
    pkg = subprocess.run(["dpkg-deb", "-f", str(deb), "Package"], capture_output=True,
                         text=True, check=True).stdout.strip()
    scp_to(deb, f"/tmp/{deb.name}")
    log(f"installing {pkg} from {deb.name}")
    r = ssh(f"export DEBIAN_FRONTEND=noninteractive; "
            f"apt-get install -y --no-install-recommends /tmp/{shlex.quote(deb.name)} "
            f"|| dpkg -i {'--force-depends ' if getattr(a, 'force_depends', False) else ''}/tmp/{shlex.quote(deb.name)}", check=False, capture=True)
    print(r.stdout[-4000:])
    status = ssh(f"dpkg-query -W -f='${{Status}}' {shlex.quote(pkg)}", check=False,
                 capture=True).stdout.strip()
    ok = status == "install ok installed" or (
        getattr(a, "force_depends", False) and status.startswith("install ok"))
    if not ok:
        print(r.stderr[-4000:], file=sys.stderr)
        sys.exit(f"{pkg} did not install cleanly")
    log(f"{pkg} installed; launcher entries: {', '.join(desktop_entries(pkg)) or 'NONE'}")
    return pkg


def cmd_launch(a):
    target = a.target
    if target.endswith(".desktop"):
        entry = target
    else:
        entries = desktop_entries(target)
        if not entries:
            sys.exit(f"no APPLaunch .desktop entry in package {target}")
        entry = entries[0]
    fields = parse_desktop(ssh(f"cat {shlex.quote(entry)}", capture=True).stdout)
    exe = fields.get("Exec")
    if not exe:
        sys.exit(f"{entry} has no Exec=")
    if fields.get("Terminal", "false").lower() == "true":
        log("note: Terminal=true apps run inside APPLaunch's terminal page; launching directly")
    # APPLaunch hands the framebuffer to the child and stops drawing; do the same.
    if not a.keep_launcher:
        ssh("for u in $(systemctl list-units --type=service --no-legend --plain | awk '{print $1}' "
            "| grep -iE 'applaunch|launcher'); do systemctl stop $u; done; pkill -STOP -x APPLaunch; true",
            check=False)
    user_prefix = "" if a.user == "root" else f"runuser -u {shlex.quote(a.user)} -- "
    ssh(f"cd /usr/share/APPLaunch 2>/dev/null || cd /; "
        f"nohup {user_prefix}{exe} > /tmp/cz-app.log 2>&1 & echo $! > /tmp/cz-app.pid", check=True)
    log(f"launched {fields.get('Name', exe)}: {exe}")


def cmd_alive(a):
    r = ssh("kill -0 $(cat /tmp/cz-app.pid) 2>/dev/null", check=False)
    print("running" if r.returncode == 0 else "exited")
    return r.returncode == 0


def press(q, keys, hold_ms=60):
    """Press a chord, e.g. ['ctrl', 'c'], or a single key."""
    codes = [{"type": "qcode", "data": KEY_ALIASES.get(k.lower(), k.lower())} for k in keys]
    q.cmd("send-key", keys=codes, **{"hold-time": hold_ms})


def cmd_key(a):
    q = qmp()
    for spec in a.keys:
        press(q, spec.split("+"))
        time.sleep(a.delay)
    q.close()


def cmd_type(a):
    q = qmp()
    for ch in a.text:
        if ch.isupper():
            press(q, ["shift", ch.lower()])
        elif ch in SHIFTED:
            press(q, ["shift", SHIFTED[ch]])
        elif ch == "\n":
            press(q, ["ret"])
        else:
            press(q, [ch])
        time.sleep(a.delay)
    q.close()


def cmd_screenshot(a, q=None):
    out = Path(a.out).resolve()
    out.parent.mkdir(parents=True, exist_ok=True)
    own = q is None
    q = q or qmp()
    try:
        q.cmd("screendump", filename=str(out), format="png")
    except RuntimeError:
        ppm = out.with_suffix(".ppm")  # QEMU < 7.1 only writes PPM
        q.cmd("screendump", filename=str(ppm))
        if shutil.which("convert"):
            subprocess.run(["convert", str(ppm), str(out)], check=True)
            ppm.unlink()
        else:
            out = ppm
    if own:
        q.close()
    log(f"screenshot: {out}")
    return out


def png_stats(path):
    """(width, height, distinct colours) using only the stdlib (8-bit RGB/RGBA PNG)."""
    import struct
    import zlib
    data = Path(path).read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    pos, idat = 8, b""
    w = h = 0
    ctype = 2
    while pos < len(data):
        ln, typ = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + ln]
        if typ == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
        elif typ == b"IDAT":
            idat += body
        pos += 12 + ln
    bpp = {2: 3, 6: 4}.get(ctype)
    if not bpp:
        return w, h, -1
    raw = zlib.decompress(idat)
    stride = w * bpp
    prev = bytearray(stride)
    colours = set()
    i = 0
    for _ in range(h):
        f = raw[i]; line = bytearray(raw[i + 1:i + 1 + stride]); i += 1 + stride
        for x in range(stride):
            left = line[x - bpp] if x >= bpp else 0
            up = prev[x]; ul = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + left) & 255
            elif f == 2: line[x] = (line[x] + up) & 255
            elif f == 3: line[x] = (line[x] + (left + up) // 2) & 255
            elif f == 4:
                p = left + up - ul; pa, pb, pc = abs(p - left), abs(p - up), abs(p - ul)
                line[x] = (line[x] + (left if pa <= pb and pa <= pc else up if pb <= pc else ul)) & 255
        for x in range(0, stride, bpp * 4):  # sample every 4th pixel
            colours.add(bytes(line[x:x + 3]))
        prev = line
    return w, h, len(colours)


def cmd_smoke(a):
    """install -> launch -> wait -> screenshot -> keys -> screenshot -> report"""
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    report = {"deb": str(a.deb), "checks": {}, "screenshots": []}
    fresh = not (STATE / "vm.json").exists()
    if fresh:
        cmd_boot(argparse.Namespace(**{**vars(BOOT_DEFAULTS), **(a.boot or {})}))
    try:
        pkg = cmd_install(argparse.Namespace(deb=a.deb, force_depends=a.force_depends))
        report["package"] = pkg
        report["checks"]["installed"] = True
        entries = desktop_entries(pkg)
        report["checks"]["launcher_entry"] = bool(entries)
        cmd_launch(argparse.Namespace(target=pkg, keep_launcher=False, user=a.user))
        time.sleep(a.wait)
        shot = cmd_screenshot(argparse.Namespace(out=out / "01-launch.png"))
        report["screenshots"].append(shot.name)
        stats = png_stats(shot)
        alive = ssh("kill -0 $(cat /tmp/cz-app.pid) 2>/dev/null", check=False).returncode == 0
        report["checks"]["running_after_launch"] = alive
        if stats:
            report["screen"] = {"width": stats[0], "height": stats[1], "colours": stats[2]}
            report["checks"]["screen_320x170"] = (stats[0], stats[1]) == (LCD_W, LCD_H)
            report["checks"]["screen_not_blank"] = stats[2] > 1
        q = qmp()
        i = 1
        for step in a.keys or []:
            if step.startswith("type:"):
                for ch in step[5:]:
                    press(q, ["shift", ch.lower()] if ch.isupper() else [KEY_ALIASES.get(ch, ch)])
                    time.sleep(0.1)
            elif step.startswith("sleep:"):
                time.sleep(float(step[6:]))
                continue
            else:
                press(q, step.split("+"))
            time.sleep(a.key_wait)
            i += 1
            shot = cmd_screenshot(argparse.Namespace(out=out / f"{i:02d}-{re.sub(r'[^a-z0-9]+', '_', step.lower())[:20]}.png"), q)
            report["screenshots"].append(shot.name)
        q.close()
        if a.keys:
            report["checks"]["running_after_keys"] = ssh(
                "kill -0 $(cat /tmp/cz-app.pid) 2>/dev/null", check=False).returncode == 0
        scp_from("/tmp/cz-app.log", out / "app.log")
        if a.after:
            report["checks"]["vm_test"] = subprocess.run([a.after, str(out)]).returncode == 0
    finally:
        if fresh and not a.keep_vm:
            cmd_stop(None)
    report["passed"] = all(report["checks"].values())
    (out / "report.json").write_text(json.dumps(report, indent=2))
    print(json.dumps(report, indent=2))
    if not report["passed"]:
        sys.exit(1)


BOOT_DEFAULTS = argparse.Namespace(
    image=None, kernel=None, root="/dev/vda2", cpu="cortex-a53", smp=4, mem="1G",
    qemu="qemu-system-aarch64", accel=None, display=None, no_audio=False, ssh_port=None,
    timeout=600)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    b = sub.add_parser("boot", help="start the VM in the background and wait for SSH")
    b.add_argument("--image", help="base disk (default .cache/image.qcow2)")
    b.add_argument("--kernel", help="dir with vmlinuz, initrd.img, id_ed25519 (default .cache/boot)")
    b.add_argument("--root", default="/dev/vda2", help="root partition inside the VM")
    b.add_argument("--cpu", default="cortex-a53", help="CPU model (the device is Cortex-A53)")
    b.add_argument("--smp", type=int, default=4)
    b.add_argument("--mem", default="1G")
    b.add_argument("--qemu", default="qemu-system-aarch64")
    b.add_argument("--accel", help="e.g. kvm on an arm64 Linux host, hvf on Apple Silicon")
    b.add_argument("--display", help="gtk/sdl/cocoa to watch the 320x170 screen live")
    b.add_argument("--no-audio", action="store_true")
    b.add_argument("--ssh-port", type=int)
    b.add_argument("--timeout", type=int, default=600)
    b.set_defaults(fn=cmd_boot)

    sub.add_parser("stop", help="power off the VM").set_defaults(fn=cmd_stop)
    s = sub.add_parser("ssh", help="run a command in the VM (or open a shell)")
    s.add_argument("command", nargs=argparse.REMAINDER)
    s.set_defaults(fn=cmd_ssh)
    i = sub.add_parser("install", help="install a .deb (apt resolves its Depends)")
    i.add_argument("deb")
    i.add_argument("--force-depends", action="store_true",
                   help="install even if Depends can't be met (stand-in images only)")
    i.set_defaults(fn=cmd_install)
    l = sub.add_parser("launch", help="start an app the way APPLaunch does (.desktop Exec=)")
    l.add_argument("target", help="package name or path of a .desktop file in the VM")
    l.add_argument("--keep-launcher", action="store_true", help="don't pause APPLaunch")
    l.add_argument("--user", default="root", help="run as this guest user (default root)")
    l.set_defaults(fn=cmd_launch)
    sub.add_parser("alive", help="is the launched app still running?").set_defaults(fn=cmd_alive)
    k = sub.add_parser("key", help="press keys: enter, esc, up, a, ctrl+c ...")
    k.add_argument("keys", nargs="+")
    k.add_argument("--delay", type=float, default=0.3)
    k.set_defaults(fn=cmd_key)
    t = sub.add_parser("type", help="type a string")
    t.add_argument("text")
    t.add_argument("--delay", type=float, default=0.08)
    t.set_defaults(fn=cmd_type)
    sc = sub.add_parser("screenshot", help="save the 320x170 screen as PNG")
    sc.add_argument("out")
    sc.set_defaults(fn=cmd_screenshot)
    sm = sub.add_parser("smoke", help="install + launch + screenshots + checks, writes report.json")
    sm.add_argument("deb")
    sm.add_argument("--out", default="results")
    sm.add_argument("--wait", type=float, default=15, help="seconds to let the app start")
    sm.add_argument("--keys", nargs="*", help="steps: enter, down, ctrl+c, type:hello, sleep:2")
    sm.add_argument("--key-wait", type=float, default=2.0)
    sm.add_argument("--user", default="root")
    sm.add_argument("--keep-vm", action="store_true")
    sm.add_argument("--after", help="program to run while the VM is up; gets the results folder, must exit with 0")
    sm.add_argument("--force-depends", action="store_true",
                    help="install even if Depends can't be met (stand-in images only)")
    sm.set_defaults(fn=cmd_smoke, boot=None)
    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
