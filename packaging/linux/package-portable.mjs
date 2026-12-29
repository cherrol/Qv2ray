#!/usr/bin/env node
// Build the portable Linux x64 packages from an installed AppDir:
//   - an AppImage for desktop use;
//   - a tar.zst containing the same bundle for systems without FUSE / FUSE 2.
// Proxy cores and packaging tools come from official releases and are checked
// against the pins in dependencies.json. The build must run on the oldest
// Linux baseline Qv2ray promises to support (see the Linux CI workflow).

import { createHash } from "node:crypto";
import {
  chmodSync,
  cpSync,
  existsSync,
  lstatSync,
  mkdirSync,
  readFileSync,
  readdirSync,
  renameSync,
  rmSync,
  statSync,
  writeFileSync,
} from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { fileURLToPath } from "node:url";

const scriptDir = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(scriptDir, "..", "..");
const manifest = JSON.parse(readFileSync(path.join(scriptDir, "dependencies.json"), "utf8"));
const safeName = /^[A-Za-z0-9][A-Za-z0-9._+-]*$/;
const sha256Pattern = /^[0-9a-f]{64}$/;

function defaultVersion() {
  const version = readFileSync(path.join(repoRoot, "makespec", "VERSION"), "utf8").trim();
  const suffix = readFileSync(path.join(repoRoot, "makespec", "VERSIONSUFFIX"), "utf8").trim();
  return `${version}${suffix}`;
}

function parseArgs(argv) {
  const options = {
    version: defaultVersion(),
    appdir: path.join(repoRoot, "build", "AppDir"),
    output: path.join(repoRoot, "build", "artifacts"),
    cache: path.join(repoRoot, "build", "linux-downloads"),
    stage: path.join(repoRoot, "build", "linux-staging"),
  };
  const valueFor = (flag, value) => {
    if (!value || value.startsWith("--")) throw new Error(`Missing value for ${flag}`);
    return path.resolve(value);
  };
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    if (arg === "--version") options.version = argv[++i];
    else if (arg === "--appdir") options.appdir = valueFor(arg, argv[++i]);
    else if (arg === "--output") options.output = valueFor(arg, argv[++i]);
    else if (arg === "--cache") options.cache = valueFor(arg, argv[++i]);
    else if (arg === "--stage") options.stage = valueFor(arg, argv[++i]);
    else if (arg === "--help" || arg === "-h") {
      console.log(
        [
          "Usage: node packaging/linux/package-portable.mjs [options]",
          "  --version <version>    Package version (default: makespec/VERSION + VERSIONSUFFIX)",
          "  --appdir <dir>         CMake install tree containing usr/bin/qv2ray (default: build/AppDir)",
          "  --output <dir>         Artifact directory (default: build/artifacts)",
          "  --cache <dir>          Verified download/tool cache (default: build/linux-downloads)",
          "  --stage <dir>          Clean staging directory (default: build/linux-staging)",
        ].join("\n"),
      );
      process.exit(0);
    } else throw new Error(`Unknown argument: ${arg}`);
  }
  if (!options.version) throw new Error("Package version must not be empty");
  if (!safeName.test(options.version))
    throw new Error(`Package version contains unsupported characters: ${options.version}`);
  return options;
}

function validateManifest() {
  if (manifest.architecture !== "x64" || process.arch !== "x64")
    throw new Error(`The Linux universal package is currently built for x64 only (runner: ${process.arch})`);
  for (const item of [...manifest.cores, ...manifest.tools]) {
    if (!safeName.test(item.id)) throw new Error(`Unsafe dependency id: ${item.id}`);
    if (!/^https:\/\//.test(item.url)) throw new Error(`Dependency URL must use HTTPS: ${item.id}`);
    if (!sha256Pattern.test(item.sha256)) throw new Error(`Invalid SHA-256 pin for ${item.id}`);
  }
  for (const core of manifest.cores) {
    if (core.license && !safeName.test(core.license.filename))
      throw new Error(`Unsafe license filename for ${core.id}`);
  }
}

function inside(base, relative) {
  const result = path.resolve(base, relative);
  if (result !== base && !result.startsWith(base + path.sep))
    throw new Error(`Path escapes its destination: ${relative}`);
  return result;
}

function sha256File(file) {
  return createHash("sha256").update(readFileSync(file)).digest("hex");
}

function run(command, args, options = {}) {
  console.log(`[run] ${path.isAbsolute(command) ? path.basename(command) : command} ${args.join(" ")}`);
  const result = spawnSync(command, args, { stdio: "inherit", ...options });
  if (result.error) throw result.error;
  if (result.status !== 0)
    throw new Error(`${path.basename(command)} exited with code ${result.status}`);
}

async function ensureVerifiedDownload(item, destination, label) {
  if (existsSync(destination) && sha256File(destination) === item.sha256) {
    console.log(`[cache] ${label}: verified ${item.sha256}`);
    return destination;
  }

  mkdirSync(path.dirname(destination), { recursive: true });
  const temporary = `${destination}.download`;
  rmSync(temporary, { force: true });
  let lastError;
  for (let attempt = 1; attempt <= 4; attempt++) {
    try {
      console.log(`[download] ${label} (attempt ${attempt}/4)`);
      const response = await fetch(item.url, {
        redirect: "follow",
        headers: { "User-Agent": "Qv2ray-Linux-Portable-Packager" },
      });
      if (!response.ok) throw new Error(`HTTP ${response.status} ${response.statusText}`);
      writeFileSync(temporary, Buffer.from(await response.arrayBuffer()));
      const actual = sha256File(temporary);
      if (actual !== item.sha256)
        throw new Error(`SHA-256 mismatch for ${label}: expected ${item.sha256}, got ${actual}`);
      rmSync(destination, { force: true });
      renameSync(temporary, destination);
      console.log(`[verified] ${label}: SHA-256 ${actual}`);
      return destination;
    } catch (error) {
      lastError = error;
      rmSync(temporary, { force: true });
      console.warn(`[retry] ${label}: ${error.message}`);
    }
  }
  throw new Error(`Unable to download and verify ${label} from ${item.url}: ${lastError}`);
}

function findOnPath(names) {
  for (const name of names) {
    const result = spawnSync("sh", ["-c", `command -v -- "$1"`, "sh", name], { encoding: "utf8" });
    if (result.status === 0 && result.stdout.trim()) return { name, path: result.stdout.trim() };
  }
  return null;
}

function qmakeQuery(qmake, key) {
  const result = spawnSync(qmake, ["-query", key], { encoding: "utf8" });
  const value = result.stdout?.trim();
  if (result.error || result.status !== 0 || !value)
    throw new Error(`Unable to query ${key} from qmake (${qmake}): ${result.error?.message || result.stderr}`);
  return value;
}

function checkFile(file, minSize = 1) {
  if (!existsSync(file) || statSync(file).size < minSize)
    throw new Error(`Missing or empty file in package: ${file}`);
}

async function main() {
  validateManifest();
  const options = parseArgs(process.argv.slice(2));
  if (process.platform !== "linux") throw new Error("The Linux universal package must be built on Linux");
  const packageName = `Qv2ray-${options.version}-linux-${manifest.architecture}`;
  const qmakeSetting = process.env.QMAKE || findOnPath(["qmake6", "qmake"])?.path;
  if (!qmakeSetting) throw new Error("Qt qmake was not found. Put qmake6 on PATH or set QMAKE to its path.");

  for (const required of [
    ["usr/bin/qv2ray"],
    ["usr/share/applications/qv2ray.desktop"],
    ["usr/share/icons/hicolor/scalable/apps/qv2ray.svg"],
    ["usr/share/icons/hicolor/256x256/apps/qv2ray.png"],
  ]) {
    checkFile(inside(options.appdir, required[0]));
  }

  const toolsDir = path.join(options.cache, "tools");
  for (const tool of manifest.tools) {
    const destination = path.join(toolsDir, tool.id);
    await ensureVerifiedDownload(tool, destination, `${tool.name} ${tool.version}`);
    chmodSync(destination, 0o755);
  }

  const stageRoot = path.resolve(options.stage);
  rmSync(stageRoot, { recursive: true, force: true });
  mkdirSync(stageRoot, { recursive: true });
  const stage = path.join(stageRoot, "AppDir");
  console.log(`[stage] Copying installed runtime from ${options.appdir}`);
  cpSync(options.appdir, stage, { recursive: true, preserveTimestamps: true, verbatimSymlinks: true });

  for (const core of manifest.cores) {
    const archive = path.join(options.cache, `${core.id}-linux-${manifest.architecture}.zip`);
    await ensureVerifiedDownload(core, archive, `${core.name} ${core.version}`);
    const destination = inside(stage, core.destination);
    mkdirSync(destination, { recursive: true });
    console.log(`[bundle] Extracting ${core.name} ${core.version} to ${core.destination}`);
    run("unzip", ["-qo", archive, "-d", destination]);
    if (core.license) {
      const license = path.join(options.cache, `${core.id}-license-${core.license.sha256.slice(0, 12)}`);
      await ensureVerifiedDownload(core.license, license, `${core.name} license`);
      cpSync(license, inside(destination, core.license.filename));
    }
    for (const file of [core.executable, ...core.assets]) checkFile(inside(destination, file));
    const executable = inside(destination, core.executable);
    chmodSync(executable, 0o755);
    const version = spawnSync(executable, ["version"], { encoding: "utf8" });
    if (version.error || version.status !== 0)
      throw new Error(`Unable to run bundled ${core.executable} version check: ${version.error || version.stderr}`);
    console.log(`[core] ${(version.stdout || "").trim().split(/\r?\n/)[0]}`);
  }

  // linuxdeploy symlinks the installed app translations into this directory
  // before its deferred copy of Qt's own translations creates it.
  mkdirSync(path.join(stage, "usr", "translations"), { recursive: true });
  // linuxdeploy selects the SVG icon; also provide a raster icon at the
  // AppDir root so appimagetool can generate a valid .DirIcon.
  cpSync(path.join(stage, "usr/share/icons/hicolor/256x256/apps/qv2ray.png"), path.join(stage, "qv2ray.png"));
  checkFile(path.join(stage, "usr/share/applications/qv2ray.desktop"));
  const desktopCheck = spawnSync("desktop-file-validate", [path.join(stage, "usr/share/applications/qv2ray.desktop")], {
    encoding: "utf8",
  });
  if (!desktopCheck.error && desktopCheck.status === 0) console.log("[validate] Desktop entry is valid");
  else console.warn("[validate] desktop-file-validate was unavailable or reported warnings; continuing");

  mkdirSync(options.output, { recursive: true });
  const bundleOutput = path.join(stageRoot, "bundle-output");
  rmSync(bundleOutput, { recursive: true, force: true });
  mkdirSync(bundleOutput, { recursive: true });
  const packedEnv = {
    ...process.env,
    APPIMAGE_EXTRACT_AND_RUN: "1",
    ARCH: "x86_64",
    QMAKE: qmakeSetting,
    // The CMake install step clears the binary's build rpath. linuxdeploy must
    // resolve the Qt libraries from the Qt installation while collecting
    // dependencies, before its Qt plugin sets up the bundle.
    LD_LIBRARY_PATH: [qmakeQuery(qmakeSetting, "QT_INSTALL_LIBS"), process.env.LD_LIBRARY_PATH]
      .filter(Boolean)
      .join(path.delimiter),
    PATH: [toolsDir, qmakeQuery(qmakeSetting, "QT_INSTALL_BINS"), process.env.PATH].filter(Boolean).join(path.delimiter),
  };
  const linuxdeploy = path.join(toolsDir, "linuxdeploy");
  run(
    linuxdeploy,
    [
      "--appdir", stage,
      "--executable", path.join(stage, "usr/bin/qv2ray"),
      "--desktop-file", path.join(stage, "usr/share/applications/qv2ray.desktop"),
      "--icon-file", path.join(stage, "usr/share/icons/hicolor/scalable/apps/qv2ray.svg"),
      "--plugin", "qt",
      "--output", "appimage",
    ],
    { cwd: bundleOutput, env: packedEnv },
  );

  if (!lstatSync(path.join(stage, "AppRun"), { throwIfNoEntry: false }))
    throw new Error("linuxdeploy did not create AppRun");
  const produced = readdirSync(bundleOutput).filter((name) => name.endsWith(".AppImage"));
  if (produced.length !== 1)
    throw new Error(`Expected one AppImage from linuxdeploy, found: ${produced.join(", ") || "none"}`);
  const appImagePath = path.join(options.output, `${packageName}.AppImage`);
  rmSync(appImagePath, { force: true });
  cpSync(path.join(bundleOutput, produced[0]), appImagePath);
  chmodSync(appImagePath, 0o755);
  checkFile(appImagePath, 1024 * 1024);

  // A tarball has no AppImage runtime to export APPDIR. Keep the generated
  // AppRun as the payload and wrap it with a relocatable launcher.
  const archiveRoot = path.join(stageRoot, packageName);
  rmSync(archiveRoot, { recursive: true, force: true });
  cpSync(stage, archiveRoot, { recursive: true, preserveTimestamps: true, verbatimSymlinks: true });
  const launcher = path.join(archiveRoot, "AppRun");
  const payloadLauncher = path.join(archiveRoot, "AppRun.real");
  renameSync(launcher, payloadLauncher);
  writeFileSync(
    launcher,
    [
      "#!/bin/sh",
      "# The extracted tarball has no AppImage runtime, so set APPDIR ourselves.",
      "set -eu",
      'APPDIR=$(CDPATH= cd -- "$(dirname -- "$(readlink -f -- "$0")")" && pwd)',
      "export APPDIR",
      'exec "$APPDIR/AppRun.real" "$@"',
      "",
    ].join("\n"),
    { mode: 0o755 },
  );
  chmodSync(launcher, 0o755);

  const tarPath = path.join(options.output, `${packageName}.tar.zst`);
  const tarPartial = `${tarPath}.building`;
  rmSync(tarPath, { force: true });
  rmSync(tarPartial, { force: true });
  run("tar", [
    "--zstd",
    "--sort=name",
    "--owner=0",
    "--group=0",
    "--numeric-owner",
    "-cf",
    tarPartial,
    "-C",
    stageRoot,
    packageName,
  ]);
  renameSync(tarPartial, tarPath);
  checkFile(tarPath, 1024 * 1024);

  const artifactPaths = [appImagePath, tarPath];
  const checksumLines = artifactPaths.map((file) => `${sha256File(file)}  ${path.basename(file)}`);
  const checksumPath = path.join(options.output, `${packageName}.sha256`);
  writeFileSync(checksumPath, `${checksumLines.join("\n")}\n`);

  console.log(`\nPackaged ${packageName}`);
  for (const core of manifest.cores) console.log(`  ${core.name} ${core.version}: ${core.destination}/${core.executable}`);
  for (const artifact of artifactPaths) {
    console.log(`  Artifact: ${artifact} (${statSync(artifact).size} bytes)`);
    console.log(`  SHA-256: ${sha256File(artifact)}`);
  }
  console.log(`  Checksums: ${checksumPath}`);
}

main().catch((error) => {
  console.error(`Packaging failed: ${error.message}`);
  process.exitCode = 1;
});
