#!/usr/bin/env bash
# Run only in a disposable Debian container with /packages mounted read-only.
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive
version=$1
cd /packages
deb="qxray-$version-Debian-amd64-Bundled.deb"
sha256sum -c "$deb.sha256"
apt-get update -qq
apt-get install -y --no-install-recommends "./$deb" xvfb xauth fonts-dejavu-core python3 desktop-file-utils
desktop-file-validate /usr/share/applications/qxray.desktop
grep -Fx 'Exec=qxray %u' /usr/share/applications/qxray.desktop
if dpkg-query -W -f='${binary:Package} ${db:Status-Status}\n' |
   grep -E '^(libqt6core6(t64)?|xray|xray-core)(:[^ ]+)? installed$'; then
    echo "Unexpected system Qt or Xray installation" >&2
    exit 1
fi

# Launch as an ordinary desktop user, from outside the installation directory.
useradd -m tester
cd /home/tester
runuser -u tester -- env HOME=/home/tester QT_QPA_PLATFORM=xcb \
    qxray_CONFIG_PATH=/home/tester/profile xvfb-run -a python3 - "$version" <<'PY'
import json
import os
from pathlib import Path
import subprocess
import sys
import time

profile = Path(os.environ["qxray_CONFIG_PATH"])
profile.mkdir()
version = subprocess.run(["qxray", "--version"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, timeout=20)
assert version.returncode == 0 and "qxray " + sys.argv[1] in version.stdout, version.stdout
app = subprocess.Popen(["qxray", "--noAutoConnection"])
try:
    settings = profile / "qxray.conf"
    for _ in range(150):
        if settings.exists() or app.poll() is not None:
            break
        time.sleep(0.1)
    assert settings.is_file() and app.poll() is None, "First launch failed"
    kernel = json.loads(settings.read_text())["kernelConfig"]
    core = Path(kernel["v2CorePath_linux"]).resolve(strict=True)
    assets = Path(kernel["v2AssetsPath_linux"]).resolve(strict=True)
    assert core == Path("/opt/qxray/usr/share/qxray/core/xray/xray") and assets == core.parent, kernel
    libraries = Path(f"/proc/{app.pid}/maps").read_text()
    assert "/opt/qxray/usr/lib/libQt6Core.so" in libraries
    assert "/opt/qxray/usr/plugins/platforms/libqxcb.so" in libraries
    probe = profile / "probe.json"
    probe.write_text(json.dumps({
        "outbounds": [{"protocol": "freedom", "tag": "direct"}],
        "routing": {"rules": [
            {"type": "field", "ip": ["geoip:private"], "outboundTag": "direct"},
            {"type": "field", "domain": ["geosite:cn"], "outboundTag": "direct"}
        ]}
    }))
    subprocess.run([core, "run", "-test", "-c", probe], check=True, timeout=15,
                   env=dict(os.environ, XRAY_LOCATION_ASSET=str(assets)))
    assert app.poll() is None, "Client exited during startup"
    app.terminate()
    assert app.wait(timeout=10) == 0, "Client failed to shut down cleanly"
    assert not list((profile / "bugreport").glob("*.stacktrace")), "Client crash report found"
    print("Verified private Qt, Xray, GEO data and clean shutdown", flush=True)
finally:
    if app.poll() is None:
        app.kill()
        app.wait()
PY
