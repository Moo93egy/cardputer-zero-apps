#!/usr/bin/env python3
"""Download the official Cardputer Zero OS image and turn it into a qcow2 base disk.

Reads the same image list M5 Imager uses, picks the newest "CardputerZero OS"
entry (or --name), verifies the SHA-256 of the download and of the extracted
image, and writes OUT.qcow2. The raw image is ~16 GB but mostly empty, so it
is written sparsely and converted straight away.

Usage: fetch_image.py OUT.qcow2 [--list URL] [--name SUBSTRING] [--keep-xz DIR]
Needs: xz, qemu-img. Only uses the Python standard library.
"""
import argparse
import hashlib
import json
import lzma
import os
import shutil
import subprocess
import sys
import tempfile
import urllib.request
from pathlib import Path

OS_LIST = "https://cardputer-zero-repo.oss-cn-shenzhen.aliyuncs.com/os-list.json"


def entries(node):
    if isinstance(node, dict):
        if node.get("url", "").endswith((".img.xz", ".img")):
            yield node
        for v in node.values():
            yield from entries(v)
    elif isinstance(node, list):
        for v in node:
            yield from entries(v)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--list", default=OS_LIST)
    ap.add_argument("--name", default="CardputerZero")
    ap.add_argument("--keep-xz", help="cache directory for the downloaded .img.xz")
    a = ap.parse_args()

    with urllib.request.urlopen(a.list, timeout=60) as r:
        data = json.load(r)
    cands = [e for e in entries(data) if a.name.lower() in e.get("name", "").lower()]
    if not cands:
        sys.exit(f"no image matching {a.name!r} in {a.list}")
    img = max(cands, key=lambda e: e.get("release_date", ""))
    print(f"image: {img['name']} {img.get('release_date')} {img['url']}")

    cache = Path(a.keep_xz or tempfile.mkdtemp())
    cache.mkdir(parents=True, exist_ok=True)
    xz = cache / Path(img["url"]).name
    want = img.get("image_download_sha256")
    if not (xz.exists() and want and sha256(xz) == want):
        print(f"downloading {int(img.get('image_download_size', 0)) / 1e9:.1f} GB ...")
        with urllib.request.urlopen(img["url"], timeout=120) as r, open(xz, "wb") as f:
            shutil.copyfileobj(r, f, 1 << 22)
        if want and sha256(xz) != want:
            sys.exit("download SHA-256 mismatch")

    raw = Path(a.out).with_suffix(".raw")
    print("extracting (sparse) ...")
    h = hashlib.sha256()
    with lzma.open(xz) as src, open(raw, "wb") as dst:
        while True:
            buf = src.read(1 << 20)
            if not buf:
                break
            h.update(buf)
            if buf.count(0) == len(buf):
                dst.seek(len(buf), os.SEEK_CUR)  # leave a hole
            else:
                dst.write(buf)
        dst.truncate()
    want = img.get("extract_sha256")
    if want and h.hexdigest() != want:
        sys.exit("extracted image SHA-256 mismatch")
    subprocess.run(["qemu-img", "convert", "-O", "qcow2", str(raw), a.out], check=True)
    raw.unlink()
    if not a.keep_xz:
        shutil.rmtree(cache, ignore_errors=True)
    Path(a.out + ".json").write_text(json.dumps(img, indent=2))
    print(f"base disk: {a.out}")


def sha256(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 22), b""):
            h.update(b)
    return h.hexdigest()


if __name__ == "__main__":
    main()
