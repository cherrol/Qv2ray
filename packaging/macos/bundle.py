"""Prepare the installed Intel qxray.app, or verify a read-only copy on a DMG."""

import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile
import urllib.request
import zipfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
CORE, = json.loads((HERE / "cores.json").read_text(encoding="utf-8"))["cores"]
CLIENT = Path("Contents/MacOS/qxray")
XRAY = Path(CORE["destination"]) / CORE["executable"]
ASSETS = Path(CORE["assets_destination"])
RESOURCES = (*CORE["assets"], "LICENSE", "README.md")


def install_core(app, archive):
    digest = hashlib.sha256(archive).hexdigest()
    if digest != CORE["sha256"]:
        raise ValueError(f"Xray archive SHA-256 mismatch: {digest}")
    with zipfile.ZipFile(io.BytesIO(archive)) as source:
        # Never extract arbitrary archive paths, permissions, or symlinks.
        for relative in (XRAY, *(ASSETS / name for name in RESOURCES)):
            data = source.read(relative.name)
            target = app / relative
            if not data or target.resolve() != target or not target.is_relative_to(app):
                raise ValueError(f"Invalid Xray file: {relative}")
            if relative == XRAY and not data.startswith(bytes.fromhex("cffaedfe07000001")):
                raise ValueError("Expected an x86_64 Mach-O Xray executable")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            target.chmod(0o755 if relative == XRAY else 0o644)
    print(f"Bundled Xray {CORE['version']} from verified archive {digest}")


def run(*command, timeout=60, **kwargs):
    result = subprocess.run(command, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=timeout, **kwargs)
    if result.returncode:
        raise RuntimeError(f"{command} failed ({result.returncode})\n{result.stdout}")
    return result.stdout


def check_load_commands(app, binary, commands, *, prepare=False):
    # Inspect the Intel slice of all plugins and libraries, including those
    # the version probe never loads. LC_ID_DYLIB is not a dependency.
    if "cmd LC_SEGMENT_64" not in commands:
        raise ValueError(f"Missing x86_64 slice: {binary}")
    executable = (app / XRAY).parent if binary == app / XRAY else (app / CLIENT).parent
    roots = {"@loader_path": binary.parent, "@executable_path": executable}
    changes = []
    for name in re.findall(r"cmd LC_(?:LOAD|LOAD_WEAK|REEXPORT|LOAD_UPWARD|LAZY_LOAD)_DYLIB\s+"
                           r"cmdsize \d+\s+name (.+?) \(offset \d+\)", commands):
        if name.startswith(("/usr/lib/", "/System/Library/")):
            continue
        prefix, _, relative = name.partition("/")
        # BundleUtilities strips the client's LC_RPATH entries while fixing its
        # linked dependencies. Qt's dynamically loaded plugins can still use
        # @rpath. Bind those references to this app before signing it.
        if prefix == "@rpath" and prepare and binary != app / XRAY:
            prefix = "@executable_path"
            relative = "../Frameworks/" + relative
            changes.extend(["-change", name, prefix + "/" + relative])
        if prefix in roots:
            dependency = (roots[prefix] / relative).resolve()
            if dependency.is_relative_to(app) and dependency.is_file():
                continue
        raise ValueError(f"Unbundled dependency of {binary}: {name}")
    if changes:
        run("install_name_tool", *changes, binary)
        check_load_commands(app, binary, run("otool", "-arch", "x86_64", "-l", binary))


def check_binaries(app, *, prepare=False):
    binaries = set()
    for path in (app / "Contents").rglob("*"):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open("rb") as stream:
            magic = stream.read(4).hex()
        if magic in ("cffaedfe", "cafebabe", "cafebabf"):  # Mach-O 64 or universal
            check_load_commands(app, path, run("otool", "-arch", "x86_64", "-l", path), prepare=prepare)
            binaries.add(path)
    for name in (CLIENT, XRAY, Path("Contents/PlugIns/platforms/libqcocoa.dylib")):
        if app / name not in binaries:
            raise ValueError(f"Missing Mach-O file: {name}")
    return binaries


def sign(app, binaries):
    identity = os.environ.get("QXRAY_MACOS_SIGN_IDENTITY", "-")
    if identity == "-":
        print("Using ad-hoc signatures for local integrity checks. No Developer ID or notarization.")
    options = ["--timestamp=none"] if identity == "-" else ["--options", "runtime", "--timestamp"]
    # Sign nested code inside out after all install-name fixes and resource changes.
    targets = binaries - {app / CLIENT}
    targets.update(p for p in app.rglob("*.framework") if not p.is_symlink())
    for path in sorted(targets, key=lambda p: len(p.parts), reverse=True) + [app]:
        run("codesign", "--force", "--sign", identity, *options, path)


def smoke_test(app, version):
    tmp = ROOT / ".tmp"
    tmp.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=tmp) as home:
        # Avoid inherited Homebrew/Qt paths and the user's profile.
        env = {"HOME": home, "TMPDIR": home, "PATH": "/usr/bin:/bin:/usr/sbin:/sbin",
               "QT_QPA_PLATFORM": "cocoa", "QT_DEBUG_PLUGINS": "1",
               "qxray_CONFIG_PATH": home, "XRAY_LOCATION_ASSET": str(app / ASSETS)}
        for path, expected in [(CLIENT, f"qxray {version}"), (XRAY, f"Xray {CORE['version'][1:]}")]:
            output = run(app / path, "--version", cwd=home, env=env, timeout=15)
            if not re.search(rf"^{re.escape(expected)}(?:\s|$)", output, re.MULTILINE):
                raise ValueError(f"Expected {expected}, got {output}")
            print(f"Verified {expected}")
        # Validate both GEO databases without listening on a port or connecting.
        config = Path(home) / "probe.json"
        config.write_text(json.dumps({
            "outbounds": [{"protocol": "freedom", "tag": "direct"}],
            "routing": {"rules": [
                {"type": "field", "ip": ["geoip:private"], "outboundTag": "direct"},
                {"type": "field", "domain": ["geosite:cn"], "outboundTag": "direct"},
            ]},
        }), encoding="utf-8")
        run(app / XRAY, "run", "-test", "-c", config, cwd=home, env=env, timeout=15)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["prepare", "verify"])
    parser.add_argument("app", type=Path)
    args = parser.parse_args()
    if sys.platform != "darwin":
        parser.error("Run this script on macOS")
    app = args.app.resolve(strict=True)
    version = "".join((ROOT / "makespec" / key).read_text().strip() for key in ("VERSION", "VERSIONSUFFIX"))
    info = plistlib.loads((app / "Contents/Info.plist").read_bytes())
    if info["CFBundleExecutable"] != CLIENT.name or info["CFBundleShortVersionString"] != version:
        raise ValueError("Expected an installed qxray.app matching the project version")
    if args.action == "prepare":
        with urllib.request.urlopen(CORE["url"], timeout=90) as response:
            install_core(app, response.read())
    for name in RESOURCES:
        path = app / ASSETS / name
        if not path.is_file() or not path.stat().st_size:
            raise ValueError(f"Missing or empty Xray resource: {name}")
    binaries = check_binaries(app, prepare=args.action == "prepare")
    if args.action == "prepare":
        sign(app, binaries)
    run("codesign", "--verify", "--strict", app / XRAY)
    run("codesign", "--verify", "--deep", "--strict", app)
    smoke_test(app, version)


if __name__ == "__main__":
    main()
