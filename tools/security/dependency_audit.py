#!/usr/bin/env python3
"""qxray dependency inventory, SBOM and OSV-based SCA helper.

Subcommands:
  sbom        Generate a deterministic CycloneDX 1.5 SBOM at sbom.cdx.json
  check-sbom  Fail if the committed sbom.cdx.json dependency inventory is stale
  osv         Query the public OSV API for the pinned source components and
              build environment packages, then write a JSON report

The script only uses the Python standard library. OSV queries are read-only
and do not upload repository content; only package names/versions and the
pinned git commit hashes are sent.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PINS_FILE = ROOT / "tools" / "security" / "dependency-pins.json"
SBOM_FILE = ROOT / "sbom.cdx.json"
OSV_ENDPOINT = "https://api.osv.dev/v1/query"


def run_git(*args: str) -> str:
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()


def load_pins() -> dict:
    return json.loads(PINS_FILE.read_text(encoding="utf-8"))


def project_version() -> str:
    return (ROOT / "makespec" / "VERSION").read_text(encoding="utf-8").strip()


def project_commit() -> str:
    return run_git("rev-parse", "HEAD")


def submodule_components() -> list[dict]:
    config = run_git("config", "--file", ".gitmodules", "--get-regexp", r"^submodule\..*\.path$")
    components: list[dict] = []
    for line in config.splitlines():
        name, path = line.split(maxsplit=1)
        url_key = name.removesuffix(".path") + ".url"
        url = run_git("config", "--file", ".gitmodules", url_key).removesuffix(".git")
        try:
            commit = subprocess.check_output(["git", "-C", str(ROOT / path), "rev-parse", "HEAD"], text=True, stderr=subprocess.DEVNULL).strip()
        except (subprocess.CalledProcessError, FileNotFoundError):
            try:
                commit = run_git("ls-tree", "HEAD", path).split()[2]
            except (subprocess.CalledProcessError, IndexError):
                continue
        component_name = Path(path).name
        purl = None
        match = re.match(r"https?://github\.com/([^/\s]+)/([^/\s]+)$", url)
        if match:
            purl = f"pkg:github/{match.group(1)}/{match.group(2)}@{commit}"
        component = {
            "type": "library",
            "name": component_name,
            "version": commit,
            "bom-ref": f"submodule:{path}",
            "properties": [
                {"name": "qxray:submodule-path", "value": path},
                {"name": "qxray:submodule-url", "value": url},
            ],
        }
        if purl:
            component["purl"] = purl
        components.append(component)
    return sorted(components, key=lambda item: item["bom-ref"])


def vendored_components(pins: dict) -> list[dict]:
    components: list[dict] = []
    for item in pins.get("vendored_components", []):
        components.append(
            {
                "type": "library",
                "name": item["name"],
                "version": item["version"],
                "bom-ref": f"vendored:{item['path']}",
                "purl": item["purl"],
                "licenses": [{"license": {"id": item["license"]}}],
                "properties": [
                    {"name": "qxray:source-path", "value": item["path"]},
                    {"name": "qxray:source-url", "value": item["url"]},
                    {"name": "qxray:upstream-commit", "value": item["commit"]},
                    {"name": "qxray:scope", "value": "vendored-source"},
                ],
            }
        )
    return sorted(components, key=lambda item: item["bom-ref"])


def vendored_source_pins(pins: dict) -> list[dict]:
    return pins.get("vendored_components", [])


def package_purl(name: str, version: str, ecosystem: str) -> str:
    distro = ecosystem.split(":", 1)[0].lower()
    encoded_version = urllib.parse.quote(version, safe=".-_~")
    return f"pkg:deb/{distro}/{name}@{encoded_version}"


def build_environment_components(pins: dict) -> list[dict]:
    env = pins.get("verification_environment", {})
    distro = env.get("distribution", "Ubuntu").lower()
    release = env.get("release", "")
    components: list[dict] = []
    for item in env.get("components", []):
        ecosystem = item.get("ecosystem", f"{env.get('distribution', 'Ubuntu')}:{release}")
        components.append(
            {
                "type": "library",
                "name": item["name"],
                "version": item["version"],
                "purl": package_purl(item["name"], item["version"], ecosystem),
                "properties": [
                    {"name": "qxray:ecosystem", "value": ecosystem},
                    {"name": "qxray:scope", "value": "historical-build-verification"},
                ],
            }
        )
    return sorted(components, key=lambda item: item["name"])


def ci_toolchain_components(pins: dict) -> list[dict]:
    return [
        {
            "type": "framework",
            "name": item["name"],
            "version": item["version"],
            "purl": item["purl"],
            "properties": [{"name": "qxray:scope", "value": "ci-toolchain"}],
        }
        for item in pins.get("ci_toolchain", [])
    ]


def windows_runtime_components(pins: dict) -> list[dict]:
    return [
        {
            "type": "library",
            "name": item["name"],
            "version": item["version"],
            "purl": item["purl"],
            "bom-ref": f"vcpkg:x64-windows:{item['name']}",
            "licenses": [{"license": {"id": item["license"]}}],
            "properties": [
                {"name": "qxray:ecosystem", "value": "vcpkg"},
                {"name": "qxray:triplet", "value": "x64-windows"},
                {"name": "qxray:scope", "value": "windows-runtime"},
            ],
        }
        for item in pins.get("windows_runtime_components", [])
    ]


def bundled_core_components(platform: str, manifest_path: str) -> list[dict]:
    """Keep each platform's archive and install location independently verifiable."""
    manifest = json.loads((ROOT / "packaging" / manifest_path).read_text(encoding="utf-8"))
    components = []
    for item in manifest.get("cores", []):
        components.append(
            {
                "type": "application",
                "name": item["name"],
                "version": item["version"],
                "bom-ref": f"{platform}-core:{item['id']}",
                "purl": f"pkg:generic/{item['id']}@{item['version']}",
                "properties": [
                    {"name": "qxray:scope", "value": f"{platform}-bundled-core"},
                    {"name": "qxray:source-url", "value": item["url"]},
                    {"name": "qxray:sha256", "value": item["sha256"]},
                    {"name": "qxray:install-path", "value": f"{item['destination']}/{item['executable']}"},
                    {"name": "qxray:assets-path", "value": item.get("assets_destination", item["destination"])},
                    {"name": "qxray:assets", "value": ", ".join(item["assets"])},
                ],
            }
        )
    return sorted(components, key=lambda item: item["bom-ref"])


def generate_sbom() -> dict:
    pins = load_pins()
    commit = project_commit()
    components = (
        submodule_components()
        + vendored_components(pins)
        + build_environment_components(pins)
        + ci_toolchain_components(pins)
        + windows_runtime_components(pins)
        + bundled_core_components("windows-portable", "windows/cores.json")
        + bundled_core_components("linux-portable", "linux/dependencies.json")
        + bundled_core_components("macos", "macos/cores.json")
    )
    components.sort(key=lambda item: (item["type"], item["name"], item.get("version", "")))
    serial = uuid.uuid5(uuid.NAMESPACE_URL, f"https://github.com/qxray/qxray@{commit}")
    return {
        "bomFormat": "CycloneDX",
        "specVersion": "1.5",
        "serialNumber": f"urn:uuid:{serial}",
        "version": 1,
        "metadata": {
            "component": {
                "type": "application",
                "name": "qxray",
                "version": project_version(),
                "purl": f"pkg:github/qxray/qxray@{commit}",
                "licenses": [{"license": {"id": "GPL-3.0-or-later"}}],
            },
            "tools": [{"vendor": "qxray", "name": "dependency_audit.py", "version": "1"}],
            "properties": [
                {"name": "qxray:git-commit", "value": commit},
                {"name": "qxray:sbom-generated-by", "value": "tools/security/dependency_audit.py"},
            ],
        },
        "components": components,
    }


def write_sbom(path: Path) -> None:
    data = generate_sbom()
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def _inventory_view(data: dict) -> dict:
    """Return the SBOM without its self-referential project commit fields.

    The tracked SBOM is generated before the commit that adds it, so the
    recorded project commit is necessarily the parent commit. Comparing that
    field would make ``check-sbom`` fail on every post-commit tree. The
    dependency inventory (submodule and vendored-source pins, CI toolchain,
    build packages and bundled cores) is what the check actually
    needs to protect.
    """
    view = json.loads(json.dumps(data))
    view.pop("serialNumber", None)
    metadata = view.get("metadata", {})
    component = metadata.get("component", {})
    purl = component.get("purl")
    if isinstance(purl, str) and "@" in purl:
        component["purl"] = purl.split("@", 1)[0]
    metadata["properties"] = [
        item for item in metadata.get("properties", []) if item.get("name") != "qxray:git-commit"
    ]
    return view


def check_sbom() -> int:
    if not SBOM_FILE.exists():
        print(f"missing {SBOM_FILE.relative_to(ROOT)}; run: python3 tools/security/dependency_audit.py sbom", file=sys.stderr)
        return 1
    try:
        actual = json.loads(SBOM_FILE.read_text(encoding="utf-8"))
    except json.JSONDecodeError as error:
        print(f"{SBOM_FILE.relative_to(ROOT)} is not valid JSON: {error}", file=sys.stderr)
        return 1
    if _inventory_view(actual) != _inventory_view(generate_sbom()):
        print(f"{SBOM_FILE.relative_to(ROOT)} is stale; regenerate it with the sbom subcommand.", file=sys.stderr)
        return 1
    print(f"{SBOM_FILE.relative_to(ROOT)} dependency inventory is up to date")
    return 0


def osv_query(payload: dict, retries: int = 3) -> list[dict]:
    body = json.dumps(payload).encode("utf-8")
    for attempt in range(retries):
        request = urllib.request.Request(
            OSV_ENDPOINT,
            data=body,
            headers={"Content-Type": "application/json", "User-Agent": "qxray-dependency-audit/1"},
        )
        try:
            with urllib.request.urlopen(request, timeout=30) as response:
                return json.loads(response.read().decode("utf-8")).get("vulns", [])
        except urllib.error.HTTPError as error:
            if error.code == 429 and attempt + 1 < retries:
                time.sleep(2 ** attempt)
                continue
            raise
    return []


VULN_ENDPOINT = "https://api.osv.dev/v1/vulns/"


def osv_vuln_detail(vuln_id: str) -> dict:
    request = urllib.request.Request(
        VULN_ENDPOINT + urllib.parse.quote(vuln_id, safe=""),
        headers={"User-Agent": "qxray-dependency-audit/1"},
    )
    try:
        with urllib.request.urlopen(request, timeout=30) as response:
            return json.loads(response.read().decode("utf-8"))
    except Exception:
        return {}


def vuln_detail_fields(vuln_id: str) -> dict:
    detail = osv_vuln_detail(vuln_id)
    fixed_versions = sorted(
        {
            event["fixed"]
            for affected in detail.get("affected", [])
            for ranges in affected.get("ranges", [])
            for event in ranges.get("events", [])
            if isinstance(event, dict) and "fixed" in event
        }
    )
    return {
        "summary": detail.get("summary", ""),
        "severity": [entry.get("score", "") for entry in detail.get("severity", [])],
        "fixed_versions": fixed_versions,
        "references": [reference.get("url", "") for reference in detail.get("references", [])][:3],
    }


def run_osv(output: Path, fail_on_findings: bool) -> int:
    pins = load_pins()
    env = pins.get("verification_environment", {})
    ecosystem = f"{env.get('distribution', 'Ubuntu')}:{env.get('release', '')}"
    queries: list[tuple[str, dict]] = []

    for item in env.get("components", []):
        queries.append(
            (
                f"{item['name']}@{item['version']}",
                {"package": {"ecosystem": ecosystem, "name": item["name"]}, "version": item["version"]},
            )
        )
    for component in submodule_components():
        commit = component["version"]
        queries.append((f"{component['name']}@{commit[:12]}", {"commit": commit}))
    for component in vendored_source_pins(pins):
        commit = component["commit"]
        queries.append((f"{component['name']}@{commit[:12]}", {"commit": commit}))

    findings: list[dict] = []
    for label, payload in queries:
        print(f"OSV: {label}", flush=True)
        try:
            vulns = osv_query(payload)
        except Exception as error:  # keep the remaining audit usable
            findings.append({"query": label, "error": str(error)})
            continue
        for vuln in vulns:
            vuln_id = vuln.get("id", "")
            detail = vuln_detail_fields(vuln_id) if vuln_id else {}
            findings.append(
                {
                    "query": label,
                    "id": vuln_id,
                    "aliases": vuln.get("aliases", []),
                    "modified": vuln.get("modified"),
                    **detail,
                }
            )

    report = {
        "generated_at": datetime.now(timezone.utc).isoformat(),
        "ecosystem": ecosystem,
        "queries": len(queries),
        "findings": findings,
    }
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

    errors = [finding for finding in findings if "error" in finding]
    vulnerabilities = [finding for finding in findings if "id" in finding]
    print(f"OSV findings: {len(vulnerabilities)} vulnerabilities, {len(errors)} query errors")
    for finding in vulnerabilities[:20]:
        print(f"  {finding['id']}: {finding['query']} {finding['summary'][:100]}")
    if findings:
        print(f"report: {output}")
    if fail_on_findings and vulnerabilities:
        return 1
    if errors and len(errors) == len(queries):
        return 2
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    subparsers.add_parser("sbom", help="write sbom.cdx.json")
    subparsers.add_parser("check-sbom", help="fail when the sbom.cdx.json dependency inventory is stale")
    osv_parser = subparsers.add_parser("osv", help="query OSV for pinned dependencies")
    osv_parser.add_argument("--output", type=Path, default=ROOT / ".cache" / "security" / "osv-report.json")
    osv_parser.add_argument("--fail-on-findings", action="store_true")
    args = parser.parse_args()

    if args.command == "sbom":
        write_sbom(SBOM_FILE)
        print(f"wrote {SBOM_FILE.relative_to(ROOT)}")
        return 0
    if args.command == "check-sbom":
        return check_sbom()
    return run_osv(args.output, args.fail_on_findings)


if __name__ == "__main__":
    raise SystemExit(main())
