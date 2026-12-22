#!/usr/bin/env python3
"""Pre-publish checks for a Cardputer Zero app: the .deb and its store listing.

Catches what `czdev publish` or the store's CI would reject, plus a few things
that only show up on the device, before anything is uploaded:

  * .deb: arm64, valid package name, not a placeholder Maintainer, has an
    APPLaunch .desktop entry whose Exec points at an executable shipped in the
    package (and passes APPLaunch's shell-metacharacter rule), icon present,
    binaries are aarch64 ELF, no systemd *system* service running as root, no
    setuid or device files, files only where the store's install_path_policy.py
    allows them, no maintainer-script commands the store calls dangerous.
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

POLICY_BASE = "https://raw.githubusercontent.com/CardputerZero/packages/main/.github/scripts/"
CACHE = Path(os.environ.get("CZ_CACHE", Path(__file__).resolve().parent / ".cache"))
SHELL_META = set(";&|`$<>(){}[]*?!~\\\"'\n")
SYSTEMD_SYSTEM_DIRS = ("lib/systemd/system/", "usr/lib/systemd/system/", "etc/systemd/system/")

# The pattern validate-package-pr.sh greps for in preinst, postinst, prerm and postrm.
DANGEROUS = re.compile(
    r"rm\s+(-[a-zA-Z]+\s+)*(/(\s|$)|/(bin|etc|usr|var|home|boot|lib))"
    r"|(curl|wget)[^|]*\|\s*(ba)?sh|mkfs|/etc/(passwd|shadow|sudoers)|dd\s[^|]*of=/dev/")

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
    for path, (m, _) in files.items():
        if m.mode & 0o6000 and not m.isdir():
            err(f"{path} is setuid or setgid")
        if m.isdev():
            err(f"{path} is a device file")
    check_paths(deb, pkg)
    check_scripts(deb)
    return pkg, deb_field(deb, "Version"), maint


def check_paths(deb, pkg):
    script = policy_script("install_path_policy.py")
    if not script:
        return
    with tempfile.TemporaryDirectory(prefix="cz-lint-") as tmp:
        out = Path(tmp) / "bad-paths.txt"
        r = subprocess.run([sys.executable, "-I", str(script), pkg, str(Path(deb).resolve()), str(out)],
                           env=dict(os.environ, BOT_COMMENT_LANGUAGE="en"), capture_output=True, text=True)
        if r.returncode:
            err(f"the store's path check did not run: {r.stderr.strip()[-300:]}")
        if out.is_file():
            for line in out.read_text(encoding="utf-8").splitlines():
                if line.strip():
                    err("disallowed location: " + line.strip())


def check_scripts(deb):
    with tempfile.TemporaryDirectory(prefix="cz-lint-") as tmp:
        ctrl = Path(tmp) / "ctrl"
        subprocess.run(["dpkg-deb", "-e", str(deb), str(ctrl)], check=True)
        for name in ("preinst", "postinst", "prerm", "postrm"):
            f = ctrl / name
            if not f.is_file():
                continue
            for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
                if DANGEROUS.search(line):
                    err(f"{name}: the store rejects this as dangerous: {line.strip()}")


def policy_script(name):
    CACHE.mkdir(parents=True, exist_ok=True)
    p = CACHE / name
    try:
        with urllib.request.urlopen(POLICY_BASE + name, timeout=20) as r:
            p.write_bytes(r.read())
    except Exception as e:
        if not p.exists():
            warn(f"could not fetch the store's {name} ({e}); its checks were skipped")
            return None
        warn(f"using the cached {name} (fetch failed)")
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
    script = policy_script("store_meta_policy.py")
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
