#!/usr/bin/env bash
# Package an already verified, extracted Linux x64 portable archive.
set -euo pipefail
umask 022
export LC_ALL=C

fail() { echo "package-deb: $*" >&2; exit 1; }
[[ $# == 3 ]] || fail "usage: $0 <AppDir> <output directory> <version>"
repo=$(cd "$(dirname "$0")/../.." && pwd -P)
src=$(realpath -e -- "$1")
output=$(realpath -m -- "$2")
version=$3
deb_version=$(dpkg-parsechangelog -l"$repo/debian/changelog" -S Version)
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+([+-][A-Za-z0-9.-]+)?$ &&
   ${deb_version%-*} == "${version/-/\~}" ]] || fail "version $version does not match $deb_version"
name="qxray-$version-Debian-amd64-Bundled.deb"

mkdir -p "$repo/.tmp" "$output"
work=$(mktemp -d "$repo/.tmp/deb-bundle.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
export TMPDIR="$work"
root="$work/root"
app="$root/opt/qxray"
doc="$root/usr/share/doc/qxray"
mkdir -p "$app" "$doc" "$root/DEBIAN" "$root/usr/bin" "$root/usr/share/man/man1"

# Select only runtime files. In particular, never copy an AppDir's entire
# usr/ tree to the host or include local settings, logs or package scripts.
cd "$src"
runtime=(
    AppRun AppRun.real usr/bin/{qxray,qt.conf} usr/lib/lib*.so.* usr/plugins/*/*.so
    usr/share/qxray/core/xray/{xray,geoip.dat,geosite.dat,LICENSE,README.md}
    usr/share/qxray/lang/*.qm usr/translations/*.qm usr/share/doc/*/copyright
)
desktop=(
    usr/share/applications/qxray.desktop usr/share/metainfo/com.github.qxray.metainfo.xml
    usr/share/icons/hicolor/*x*/apps/qxray.png usr/share/icons/hicolor/scalable/apps/qxray.svg
)
for file in "${runtime[@]}" "${desktop[@]}"; do
    [[ -f $file && -s $file && $(realpath -e -- "$file") == "$src/"* ]] || fail "missing or unsafe input: $file"
done
cp --parents -P -- "${runtime[@]}" "$app"
cp --parents -L -- "${desktop[@]}" "$root"
while IFS= read -r -d '' link; do
    [[ $(readlink "$link") != /* && -f $link && $(realpath -e "$link") == "$app/"* ]] || fail "unsafe link: $link"
done < <(find "$app" -type l -print0)
for file in usr/lib/libQt6{Core,Gui,Network,Svg,Widgets}.so.6 usr/plugins/platforms/libqxcb.so \
            usr/plugins/tls/libqopensslbackend.so usr/share/qxray/lang/zh_CN.qm; do
    [[ -s "$app/$file" ]] || fail "missing bundled runtime: $file"
done
find "$root" -type d -exec chmod 0755 {} +
find "$root" -type f -exec chmod 0644 {} +
chmod 0755 "$app"/{AppRun,AppRun.real,usr/bin/qxray,usr/share/qxray/core/xray/xray}

# The application's login launcher uses APPIMAGE as its persistent entry point.
cat > "$root/usr/bin/qxray" <<'LAUNCHER'
#!/bin/sh
export APPIMAGE=/usr/bin/qxray
export APPDIR=/opt/qxray
exec "$APPDIR/AppRun" "$@"
LAUNCHER
chmod 0755 "$root/usr/bin/qxray"
install -m 0644 "$repo/debian/copyright" "$doc/copyright"
gzip -n -9c "$repo/debian/changelog" > "$doc/changelog.Debian.gz"
gzip -n -9c "$repo/debian/qxray.1" > "$root/usr/share/man/man1/qxray.1.gz"

cd "$root"
cat > DEBIAN/control <<CONTROL
Package: qxray
Version: $deb_version
Section: net
Priority: optional
Architecture: amd64
Maintainer: $(dpkg-parsechangelog -l"$repo/debian/changelog" -S Maintainer)
Installed-Size: $(du -sk --apparent-size opt usr | awk '{n += $1} END {print n}')
Depends: libc6 (>= 2.35), libgcc-s1, libstdc++6 (>= 12), libcom-err2, libgmp10, libgpg-error0, zlib1g,
 libegl1, libgl1, libglx0, libopengl0, libx11-6, libx11-xcb1, libxcb1,
 libfontconfig1, libfreetype6, xkb-data, ca-certificates
Suggests: fonts-dejavu-core
Homepage: https://github.com/cherrol/qxray
Description: Qt desktop client with bundled Xray-core
 Includes a private Qt runtime, Xray-core and GeoIP and GeoSite data.
 A graphical desktop with X11 or XWayland is required.
CONTROL
find opt usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums
cd "$work"
dpkg-deb --root-owner-group -Zxz -z5 --build "$root" "$name"
sha256sum "$name" > "$name.sha256"
mv -- "$name" "$name.sha256" "$output/"
cd "$output"
sha256sum --check "$name.sha256"
