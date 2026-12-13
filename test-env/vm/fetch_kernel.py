#!/usr/bin/env python3
"""Download a generic arm64 kernel (+ modules) and busybox for the QEMU VM.

The Cardputer Zero image ships a Raspberry Pi kernel that cannot drive QEMU's
`virt` machine, so the VM boots the image's root filesystem with a stock
distro kernel instead. Debian trixie (what the device runs) is the default;
Ubuntu ports is supported for places that cannot reach deb.debian.org.

Usage: fetch_kernel.py OUT_DIR [--distro debian|ubuntu]

Writes OUT_DIR/debs/*.deb and OUT_DIR/kernel.json describing what was fetched.
Only uses the Python standard library.
"""
import argparse
import gzip
import json
import lzma
import re
import sys
import urllib.request
from pathlib import Path

DISTROS = {
    "debian": {
        "mirror": "https://deb.debian.org/debian",
        "suites": ["trixie-updates", "trixie"],
        "components": ["main"],
        "meta": "linux-image-arm64",
        "busybox": "busybox-static",
    },
    "ubuntu": {
        "mirror": "http://ports.ubuntu.com/ubuntu-ports",
        "suites": ["noble-updates", "noble"],
        "components": ["main", "universe"],
        "meta": "linux-image-generic",
        "busybox": "busybox-static",
    },
}


def fetch(url: str) -> bytes:
    with urllib.request.urlopen(url, timeout=120) as r:
        return r.read()


def load_index(mirror, suite, comp):
    base = f"{mirror}/dists/{suite}/{comp}/binary-arm64/Packages"
    for ext, dec in ((".xz", lzma.decompress), (".gz", gzip.decompress)):
        try:
            return dec(fetch(base + ext)).decode("utf-8", "replace")
        except Exception:
            continue
    return ""


def parse(text):
    pkgs = {}
    for block in text.split("\n\n"):
        fields, key = {}, None
        for line in block.splitlines():
            if line.startswith((" ", "\t")) and key:
                fields[key] += "\n" + line.strip()
            elif ":" in line:
                key, _, val = line.partition(":")
                fields[key] = val.strip()
        if "Package" in fields:
            pkgs.setdefault(fields["Package"], fields)  # first suite wins
    return pkgs


def deps(fields):
    out = []
    for part in (fields.get("Depends", "") + "," + fields.get("Pre-Depends", "")).split(","):
        name = part.split("|")[0].strip().split(" ")[0].split(":")[0]
        if name:
            out.append(name)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--distro", choices=DISTROS, default="debian")
    ap.add_argument("--mirror", help="override the distro mirror URL")
    a = ap.parse_args()
    cfg = dict(DISTROS[a.distro])
    if a.mirror:
        cfg["mirror"] = a.mirror.rstrip("/")

    pkgs = {}
    for suite in cfg["suites"]:
        for comp in cfg["components"]:
            for k, v in parse(load_index(cfg["mirror"], suite, comp)).items():
                pkgs.setdefault(k, v)
    if cfg["meta"] not in pkgs:
        sys.exit(f"could not find {cfg['meta']} at {cfg['mirror']}")

    # meta package -> versioned image package (and, on Ubuntu, its modules)
    image = next(d for d in deps(pkgs[cfg["meta"]]) if re.match(r"linux-image-\d", d))
    kver = image[len("linux-image-"):]
    wanted = [image]
    for extra in (f"linux-modules-{kver}", f"linux-modules-extra-{kver}"):
        if extra in pkgs:
            wanted.append(extra)
    wanted.append(cfg["busybox"])

    out = Path(a.out)
    (out / "debs").mkdir(parents=True, exist_ok=True)
    for name in wanted:
        fn = pkgs[name]["Filename"]
        dest = out / "debs" / Path(fn).name
        if not dest.exists():
            print(f"downloading {name} ({int(pkgs[name].get('Size', 0)) // 1048576} MB)")
            dest.write_bytes(fetch(f"{cfg['mirror']}/{fn}"))
    (out / "kernel.json").write_text(json.dumps(
        {"distro": a.distro, "kver": kver, "packages": wanted}, indent=2))
    print(f"kernel {kver} ready in {out}")


if __name__ == "__main__":
    main()
