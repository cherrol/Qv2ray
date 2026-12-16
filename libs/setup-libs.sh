#!/bin/bash
# Download and unpack prebuilt Qv2ray dependencies.
#
# Usage: ./setup-libs.sh <os> <category>   (e.g. windows x64)
#
# The release is pinned through QV2RAY_DEPS_RELEASE (default: release).
# Every downloaded archive is checked against libs/deps-checksums.txt. Set
# QV2RAY_DEPS_REQUIRE_CHECKSUMS=1 to fail when an archive has no checksum entry
# (CI does this); otherwise a warning is printed.
set -euo pipefail

DEPS_OS="${1:?usage: setup-libs.sh <os> <category>}"
DEPS_CATEGORY="${2:?usage: setup-libs.sh <os> <category>}"
DEPS_REPO="Qv2ray/Qv2ray-deps"
DEPS_RELEASE="${QV2RAY_DEPS_RELEASE:-release}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CHECKSUMS_FILE="${QV2RAY_DEPS_CHECKSUMS:-${SCRIPT_DIR}/deps-checksums.txt}"
DOWNLOAD_DIR="${SCRIPT_DIR}/deps/downloaded"

verify_checksum() {
    local file="$1"
    local expected
    expected="$(awk -v name="$file" '$1 !~ /^#/ && $2 == name { print $1; exit }' "$CHECKSUMS_FILE" 2>/dev/null || true)"
    if [[ -n "$expected" ]]; then
        echo "Verifying checksum for $file"
        printf '%s  %s\n' "$expected" "$file" | sha256sum -c -
    elif [[ "${QV2RAY_DEPS_REQUIRE_CHECKSUMS:-0}" == "1" ]]; then
        echo "ERROR: no checksum entry for $file in $CHECKSUMS_FILE" >&2
        return 1
    else
        echo "WARNING: no checksum entry for $file (set QV2RAY_DEPS_REQUIRE_CHECKSUMS=1 to enforce)" >&2
    fi
}

mkdir -p "$DOWNLOAD_DIR"
cd "$DOWNLOAD_DIR"

api_url="https://api.github.com/repos/${DEPS_REPO}/releases/tags/${DEPS_RELEASE}"
curl_args=(-fsSL)
if [[ -n "${GITHUB_TOKEN:-}" ]]; then
    curl_args+=(-H "Authorization: Bearer ${GITHUB_TOKEN}")
fi

echo "Resolving dependencies from ${DEPS_REPO}@${DEPS_RELEASE}"
release_json="$(curl "${curl_args[@]}" "$api_url")"
mapfile -t asset_names < <(printf '%s' "$release_json" | jq -r '.assets[].name' | grep -- "-${DEPS_CATEGORY}-${DEPS_OS}" || true)

if [[ ${#asset_names[@]} -eq 0 ]]; then
    echo "ERROR: no assets matched ${DEPS_CATEGORY}-${DEPS_OS} in ${DEPS_RELEASE}" >&2
    exit 1
fi

for name in "${asset_names[@]}"; do
    echo "Downloading: $name"
    curl -fsSL -o "$name" "https://github.com/${DEPS_REPO}/releases/download/${DEPS_RELEASE}/${name}"
    verify_checksum "$name"
done

# Archives are extracted from libs/deps so the resulting <os>-<category>
# tree can be installed into libs/<category>-<os> or libs/tools below.
cd ..
for name in "${asset_names[@]}"; do
    if [[ "$name" == *.7z ]]; then
        7z x -y "./downloaded/$name" >/dev/null
    fi
done

if [[ "$DEPS_CATEGORY" == "tools" ]]; then
    mkdir -p ../tools
    cp -rvf ./tools/. ../tools/
    rm -rvf ./tools
else
    echo "Cleaning up $DEPS_CATEGORY-$DEPS_OS"
    rm -rvf "../${DEPS_CATEGORY}-${DEPS_OS:?}"/*
    mkdir -p "../${DEPS_CATEGORY}-${DEPS_OS}"
    cp -rvf "./${DEPS_OS}-${DEPS_CATEGORY}/installed/${DEPS_CATEGORY}-${DEPS_OS}/"* "../${DEPS_CATEGORY}-${DEPS_OS}"
    rm -rvf "./${DEPS_OS}-${DEPS_CATEGORY}"
    cd ..
fi
