#!/usr/bin/env python3
"""Pre-publish checks for a Cardputer Zero app: the .deb and its store listing.

Catches what `czdev publish` or the store's CI would reject, plus a few things
that only show up on the device, before anything is uploaded:

  * .deb: arm64, valid package name, not a placeholder Maintainer, has an
    APPLaunch .desktop entry whose Exec points at an executable shipped in the
    package (and passes APPLaunch's shell-metacharacter rule), icon present,
    binaries are aarch64 ELF, no systemd *system* service running as root.
  * app-builder.json: version matches the .deb, and the store section passes
    the store's own policy script (CardputerZero/packages
    .github/scripts/store_meta_policy.py, fetched at run time and cached), the
    same check `czdev publish` runs locally.

Usage: lint.py APP_DIR [DEB]   (DEB defaults to the newest APP_DIR/{dist,build}/*.deb)
Exit code 1 if any error. Only uses the Python standard library + dpkg-deb.
"""
import io
import json
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import shutil
import urllib.request
from pathlib import Path

POLICY_URL = ("https://raw.githubusercontent.com/CardputerZero/packages/main/"
              ".github/scripts/store_meta_policy.py")
CACHE = Path(os.environ.get("CZ_CACHE", Path(__file__).resolve().parent / ".cache"))
SHELL_META = set(";&|`$<>(){}[]*?!~\\\"'\n")
SYSTEMD_SYSTEM_DIRS = ("lib/systemd/system/", "usr/lib/systemd/system/", "etc/systemd/system/")

errors, warnings = [], []


def err(msg):
    errors.append(msg)


def warn(msg):
    warnings.append(msg)


def deb_field(deb, field):
    return subprocess.run(["dpkg-deb", "-f", str(deb), field], capture_output=True,
                          text=True).stdout.strip()


def deb_files(deb):
    """{path: (TarInfo, bytes|None)} of the data archive."""
    raw = subprocess.run(["dpkg-deb", "--fsys-tarfile", str(deb)], capture_output=True,
                         check=True).stdout
    out = {}
    with tarfile.open(fileobj=io.BytesIO(raw)) as tf:
        for m in tf.getmembers():
            name = "/" + m.name.lstrip("./")
            data = tf.extractfile(m).read() if m.isfile() else None
            out[name] = (m, data)
    return out


def service_runs_as_root(text):
    in_service, user, dynamic = False, None, False
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line[0] in "#;":
            continue
        if line.startswith("["):
            in_service = line.lower() == "[service]"
            continue
        if in_service and "=" in line:
            k, _, v = line.partition("=")
            k, v = k.strip().lower(), v.strip()
            if k == "user":
                user = v
            elif k == "dynamicuser":
                dynamic = v.lower() in ("1", "yes", "true", "on")
    return not dynamic and (not user or user in ("root", "0"))


def check_deb(deb):
    pkg = deb_field(deb, "Package")
    arch = deb_field(deb, "Architecture")
    maint = deb_field(deb, "Maintainer")
    if arch != "arm64":
        err(f"Architecture is {arch!r}, the device needs arm64")
    if not re.fullmatch(r"[a-z0-9][a-z0-9.+-]+", pkg or ""):
        err(f"invalid Debian package name {pkg!r}")
    if not maint or re.search(r"todo|example\.invalid|m5stack|your name", maint, re.I):
        err(f"Maintainer is a placeholder: {maint!r} (store auto-rejects it)")
    if os.path.getsize(deb) > 2 * 1024 ** 3:
        err(".deb is over the 2 GiB GitHub release limit")

    files = deb_files(deb)
    desktops = [p for p in files if p.startswith("/usr/share/APPLaunch/applications/")
                and p.endswith(".desktop")]
    if not desktops:
        err("no /usr/share/APPLaunch/applications/*.desktop entry: the app won't appear in the launcher")
    for d in desktops:
        text = (files[d][1] or b"").decode("utf-8", "replace")
        fields = {}
        for line in text.splitlines():
            line = line.strip()
            if line and line[0] not in "#;[" and "=" in line:
                k, _, v = line.partition("=")
                fields[k.strip()] = v.strip()
        if not fields.get("Name"):
            err(f"{d}: missing Name=")
        exe = fields.get("Exec", "")
        if not exe:
            err(f"{d}: missing Exec=")
            continue
        if SHELL_META & set(exe):
            err(f"{d}: Exec contains shell metacharacters, APPLaunch refuses it: {exe}")
        prog = exe.split()[0]
        if "/" in prog:
            entry = files.get(prog)
            if not entry:
                err(f"{d}: Exec program {prog} is not in the package")
            elif entry[0].isfile():
                if not entry[0].mode & 0o111:
                    err(f"{prog} is not executable")
                data = entry[1] or b""
                if data[:4] == b"\x7fELF" and data[18:20] != b"\xb7\x00":
                    err(f"{prog} is not an aarch64 binary (wrong cross-compiler?)")
        elif prog not in ("bash", "sh", "python3", "vim", "vi", "nano"):
            err(f"{d}: Exec {prog!r} has no path and is not on APPLaunch's allow-list")
        icon = fields.get("Icon")
        if icon:
            ip = icon if icon.startswith("/") else "/usr/share/APPLaunch/" + icon
            if ip not in files:
                warn(f"{d}: Icon {icon} is not shipped in the package (ok only if another package provides it)")
        else:
            warn(f"{d}: no Icon=")
    for path, (m, data) in files.items():
        rel = path.lstrip("/")
        if m.isfile() and rel.endswith(".service") and rel.startswith(SYSTEMD_SYSTEM_DIRS):
            if service_runs_as_root((data or b"").decode("utf-8", "replace")):
                err(f"{path} runs as root; the store rejects this (add User=pi or drop the service)")
        if m.isfile() and data and data[:4] == b"\x7fELF" and data[18:20] not in (b"\xb7\x00",):
            if rel.startswith(("usr/bin/", "usr/lib/", "usr/sbin/", "opt/")):
                err(f"{path} is an ELF for another architecture")
    return pkg, deb_field(deb, "Version"), maint


def policy_script():
    CACHE.mkdir(parents=True, exist_ok=True)
    p = CACHE / "store_meta_policy.py"
    try:
        with urllib.request.urlopen(POLICY_URL, timeout=20) as r:
            p.write_bytes(r.read())
    except Exception as e:
        if not p.exists():
            warn(f"could not fetch the store policy script ({e}); store metadata not checked")
            return None
        warn("using cached store policy script (fetch failed)")
    return p


def check_store(app_dir, pkg, version, maint):
    ab = app_dir / "app-builder.json"
    if not ab.exists():
        err("app-builder.json missing (czdev publish needs it)")
        return
    raw = json.loads(ab.read_text())
    if raw.get("package_name") and raw["package_name"] != pkg:
        warn(f"app-builder.json package_name {raw['package_name']!r} != .deb Package {pkg!r}")
    if raw.get("version") and not version.startswith(raw["version"]):
        err(f"app-builder.json version {raw['version']} != .deb version {version}")
    store = raw.get("store")
    if not isinstance(store, dict):
        err('app-builder.json has no "store" section')
        return
    meta = {"title": raw.get("app_name", ""), "summary": store.get("summary", ""),
            "categories": store.get("categories", []), "screenshots": []}
    for k in ("description", "locales", "license", "source_repo", "permissions", "share_code", "author"):
        if store.get(k):
            meta[k] = store[k]
    script = policy_script()
    stage = Path(tempfile.mkdtemp(prefix="cz-lint-"))
    try:
        pdir = stage / pkg
        (pdir / "screenshots").mkdir(parents=True)
        for s in store.get("screenshots") or []:
            src = app_dir / s
            if not src.is_file():
                err(f"screenshot not found: {s}")
                continue
            shutil.copy2(src, pdir / "screenshots" / src.name)
            meta["screenshots"].append(f"screenshots/{src.name}")
        if store.get("icon"):
            src = app_dir / store["icon"]
            if src.is_file():
                shutil.copy2(src, pdir / src.name)
                meta["icon"] = src.name
            else:
                err(f"icon not found: {store['icon']}")
        if not meta["screenshots"]:
            err("store.screenshots is empty (at least one 320x170 PNG)")
        author = dict(meta.get("author") or {})
        author.setdefault("github", author.get("github") or "unknown")
        meta["author"] = author
        (pdir / "meta.json").write_text(json.dumps(meta, ensure_ascii=False))
        if script:
            env = dict(os.environ, DEB_MAINTAINER=maint)
            subprocess.run([sys.executable, "-I", str(script), pkg, str(pdir), "-",
                            str(stage / "errors.txt"), str(stage / "warnings.txt")],
                           check=False, env=env, cwd=stage)
            for name, sink in (("errors.txt", err), ("warnings.txt", warn)):
                f = stage / name
                if f.is_file():
                    for line in f.read_text(encoding="utf-8").splitlines():
                        if line.strip():
                            sink("store policy: " + line.strip())
    finally:
        shutil.rmtree(stage, ignore_errors=True)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    app_dir = Path(sys.argv[1]).resolve()
    if len(sys.argv) > 2:
        deb = Path(sys.argv[2])
    else:
        debs = sorted([*app_dir.glob("dist/*.deb"), *app_dir.glob("build/*.deb")],
                      key=lambda p: p.stat().st_mtime)
        if not debs:
            sys.exit(f"no .deb in {app_dir}/dist or build; pass one explicitly")
        deb = debs[-1]
    print(f"lint {deb}")
    pkg, version, maint = check_deb(deb)
    check_store(app_dir, pkg, version, maint)
    for w in warnings:
        print(f"  ⚠ {w}")
    for e in errors:
        print(f"  ✗ {e}")
    print(f"{len(errors)} error(s), {len(warnings)} warning(s)")
    sys.exit(1 if errors else 0)


if __name__ == "__main__":
    main()
