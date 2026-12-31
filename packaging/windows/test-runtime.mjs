// Run on the extracted release payload with no development DLLs on PATH.
import { spawnSync } from "node:child_process";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const repo = fileURLToPath(new URL("../../", import.meta.url));
const spec = (name) => readFileSync(path.join(repo, "makespec", name), "utf8").trim();
const version = spec("VERSION") + spec("VERSIONSUFFIX");
const [core] = JSON.parse(readFileSync(new URL("cores.json", import.meta.url), "utf8")).cores;
if (process.platform !== "win32" || !process.argv[2])
  throw new Error("Usage on Windows: node packaging/windows/test-runtime.mjs <extracted directory>");
const app = path.resolve(process.argv[2]);
const assets = path.join(app, core.destination);
for (const name of ["qxray.exe", "Qt6Core.dll", "platforms/qwindows.dll", "lang/zh_CN.qm", core.executable, ...core.assets]) {
  const base = [core.executable, ...core.assets].includes(name) ? assets : app;
  if (!existsSync(path.join(base, name))) throw new Error(`Missing runtime file: ${name}`);
}
mkdirSync(path.join(repo, ".tmp"), { recursive: true });
const home = mkdtempSync(path.join(repo, ".tmp", "runtime-"));
const windir = process.env.SystemRoot;
function run(executable, args) {
  const result = spawnSync(executable, args, {
    cwd: home, windowsHide: true, encoding: "utf8", timeout: 30000,
    env: {
      SystemRoot: windir, WINDIR: windir, PATH: `${windir}\\System32;${windir}`,
      TEMP: home, TMP: home, APPDATA: home, LOCALAPPDATA: home, USERPROFILE: home,
      qxray_CONFIG_PATH: home, XRAY_LOCATION_ASSET: assets,
    },
  });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`${executable} failed (${result.status}): ${result.stderr}`);
  return result.stdout + result.stderr;
}
try {
  const xray = path.join(assets, core.executable);
  if (!run(path.join(app, "qxray.exe"), ["--version"]).split(/\r?\n/).includes(`qxray ${version}`))
    throw new Error("Unexpected qxray version");
  if (!run(xray, ["version"]).startsWith(`Xray ${core.version.replace(/^v/, "")} `))
    throw new Error("Unexpected Xray version");
  const probe = path.join(home, "probe.json");
  writeFileSync(probe, JSON.stringify({
    outbounds: [{ protocol: "freedom", tag: "direct" }],
    routing: { rules: [
      { type: "field", ip: ["geoip:private"], outboundTag: "direct" },
      { type: "field", domain: ["geosite:cn"], outboundTag: "direct" },
    ] },
  }));
  run(xray, ["run", "-test", "-c", probe]);
  console.log(`Verified qxray ${version}, Xray ${core.version} and both GEO databases`);
} finally {
  rmSync(home, { recursive: true, force: true });
}
