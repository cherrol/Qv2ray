#!/usr/bin/env node
// Build the Windows x64 portable qxray package together with every proxy
// core implementation supported by qxray. Core archives are downloaded from
// their official GitHub releases and checked against the pins in cores.json.

import { createHash } from "node:crypto";
import {
  cpSync,
  existsSync,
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
const manifest = JSON.parse(readFileSync(path.join(scriptDir, "cores.json"), "utf8"));

function defaultVersion() {
  const version = readFileSync(path.join(repoRoot, "makespec", "VERSION"), "utf8").trim();
  const suffix = readFileSync(path.join(repoRoot, "makespec", "VERSIONSUFFIX"), "utf8").trim();
  return `${version}${suffix}`;
}

function parseArgs(argv) {
  const options = {
    version: defaultVersion(),
    deployment: path.join(repoRoot, "build", "deployment"),
    output: path.join(repoRoot, "build", "artifacts"),
    cache: path.join(repoRoot, "build", "core-downloads"),
    stage: path.join(repoRoot, "build", "portable-staging"),
  };
  const valueFor = (flag, value) => {
    if (!value || value.startsWith("--"))
      throw new Error(`Missing value for ${flag}`);
    return path.resolve(value);
  };
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    if (arg === "--version") options.version = argv[++i];
    else if (arg === "--deployment") options.deployment = valueFor(arg, argv[++i]);
    else if (arg === "--output") options.output = valueFor(arg, argv[++i]);
    else if (arg === "--cache") options.cache = valueFor(arg, argv[++i]);
    else if (arg === "--stage") options.stage = valueFor(arg, argv[++i]);
    else if (arg === "--help" || arg === "-h") {
      console.log(
        [
          "Usage: node packaging/windows/package-portable.mjs [options]",
          "  --version <version>    Package version (default: makespec/VERSION + VERSIONSUFFIX)",
          "  --deployment <dir>     Built Windows deployment (default: build/deployment)",
          "  --output <dir>         Artifact directory (default: build/artifacts)",
          "  --cache <dir>          Verified download cache (default: build/core-downloads)",
          "  --stage <dir>          Clean staging directory (default: build/portable-staging)",
        ].join("\n"),
      );
      process.exit(0);
    } else throw new Error(`Unknown argument: ${arg}`);
  }
  if (!options.version) throw new Error("Package version must not be empty");
  return options;
}

function findSevenZip() {
  const candidates = [
    process.env.qxray_SEVENZIP,
    "C:/Program Files/7-Zip/7z.exe",
    "C:/Program Files (x86)/7-Zip/7z.exe",
    "D:/app/7zip/7z.exe",
    "/d/app/7zip/7z.exe",
    "7z",
  ].filter(Boolean);
  for (const candidate of candidates) {
    if (candidate === "7z" || existsSync(candidate)) {
      const probe = spawnSync(candidate, ["i"], { stdio: "ignore" });
      if (!probe.error && probe.status === 0) return candidate;
    }
  }
  throw new Error("7-Zip was not found. Set qxray_SEVENZIP to the full path of 7z.exe.");
}

function runSevenZip(sevenZip, args, options = {}) {
  const result = spawnSync(sevenZip, args, { stdio: "inherit", ...options });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`7-Zip exited with code ${result.status}: ${args.join(" ")}`);
}

function sha256File(file) {
  return createHash("sha256").update(readFileSync(file)).digest("hex");
}

async function ensureCoreArchive(core, cacheDir) {
  const archive = path.join(cacheDir, `${core.id}-windows-64.zip`);
  if (existsSync(archive) && sha256File(archive) === core.sha256) {
    console.log(`[cache] ${core.name} ${core.version}: verified ${core.sha256}`);
    return archive;
  }

  mkdirSync(cacheDir, { recursive: true });
  const temporary = `${archive}.download`;
  rmSync(temporary, { force: true });
  let lastError;
  for (let attempt = 1; attempt <= 3; attempt++) {
    try {
      console.log(`[download] ${core.name} ${core.version} (attempt ${attempt}/3)`);
      const response = await fetch(core.url, {
        redirect: "follow",
        headers: { "User-Agent": "qxray-Windows-Portable-Packager" },
      });
      if (!response.ok) throw new Error(`HTTP ${response.status} ${response.statusText}`);
      writeFileSync(temporary, Buffer.from(await response.arrayBuffer()));
      const actual = sha256File(temporary);
      if (actual !== core.sha256)
        throw new Error(`SHA-256 mismatch for ${core.name}: expected ${core.sha256}, got ${actual}`);
      renameSync(temporary, archive);
      console.log(`[verified] ${core.name} ${core.version}: SHA-256 ${actual}`);
      return archive;
    } catch (error) {
      lastError = error;
      rmSync(temporary, { force: true });
    }
  }
  throw new Error(`Unable to download and verify ${core.name} from ${core.url}: ${lastError}`);
}

function copyDeploymentRuntime(deployment, stage) {
  // Core payloads are rebuilt from the verified archives below, never copied
  // from an earlier deployment. Config and logs are private to the machine.
  const skipped = new Set(["config", "core", "debug.log"]);
  let count = 0;
  for (const entry of readdirSync(deployment)) {
    if (skipped.has(entry.toLowerCase()) || entry.toLowerCase().endsWith(".pdb")) continue;
    cpSync(path.join(deployment, entry), path.join(stage, entry), { recursive: true, preserveTimestamps: true });
    count++;
  }
  for (const required of ["qxray.exe"]) {
    if (!existsSync(path.join(stage, required))) throw new Error(`Deployment is missing ${required}: ${deployment}`);
  }
  return count;
}

async function main() {
  const options = parseArgs(process.argv.slice(2));
  if (!existsSync(path.join(options.deployment, "qxray.exe")))
    throw new Error(`qxray has not been built or deployed at ${options.deployment}`);
  const sevenZip = findSevenZip();

  const packageName = `qxray-${options.version}-Windows-x64`;
  const archiveName = `${packageName}-Portable`;
  const stage = path.join(options.stage, packageName);
  rmSync(stage, { recursive: true, force: true });
  mkdirSync(stage, { recursive: true });
  console.log(`[stage] Copying qxray runtime (without local config) to ${stage}`);
  const copiedEntries = copyDeploymentRuntime(options.deployment, stage);

  for (const core of manifest.cores) {
    const archive = await ensureCoreArchive(core, options.cache);
    const destination = path.join(stage, ...core.destination.split("/"));
    mkdirSync(destination, { recursive: true });
    console.log(`[bundle] Extracting ${core.name} ${core.version} to ${core.destination}`);
    runSevenZip(sevenZip, ["x", "-tZip", archive, `-o${destination}`, "-y", "-bd", "-bso0", "-bsp0"]);
    for (const file of [core.executable, ...core.assets]) {
      const extracted = path.join(destination, file);
      if (!existsSync(extracted) || statSync(extracted).size === 0)
        throw new Error(`${core.name} archive did not provide ${file}`);
    }
  }

  // Keep the local deployed build usable immediately as well. The top-level
  // core payload is synchronized; user settings stay untouched.
  const deployedCoreDir = path.join(options.deployment, "core");
  rmSync(deployedCoreDir, { recursive: true, force: true });
  mkdirSync(path.dirname(deployedCoreDir), { recursive: true });
  cpSync(path.join(stage, "core"), deployedCoreDir, { recursive: true, preserveTimestamps: true });
  // Remove the legacy payload shipped below config by older packaging runs.
  rmSync(path.join(options.deployment, "config", "vcore"), { recursive: true, force: true });
  console.log(`[deploy] Updated bundled cores in ${deployedCoreDir}`);

  mkdirSync(options.output, { recursive: true });
  const archivePath = path.join(options.output, `${archiveName}.7z`);
  const partialPath = path.join(options.output, `${archiveName}.building.7z`);
  rmSync(partialPath, { force: true });
  console.log(`[archive] Creating ${archivePath}`);
  runSevenZip(sevenZip, ["a", "-t7z", "-mx=7", "-bd", "-bso0", "-bsp0", partialPath, "."], { cwd: stage });
  renameSync(partialPath, archivePath);
  const archiveHash = sha256File(archivePath);
  writeFileSync(`${archivePath}.sha256`, `${archiveHash}  ${path.basename(archivePath)}\n`);

  console.log(`\nPackaged ${archiveName}`);
  console.log(`  Runtime entries copied: ${copiedEntries}`);
  for (const core of manifest.cores) {
    console.log(`  ${core.name} ${core.version}: ${core.destination}/${core.executable}`);
  }
  console.log(`  Archive: ${archivePath} (${statSync(archivePath).size} bytes)`);
  console.log(`  SHA-256: ${archiveHash}`);
}

main().catch((error) => {
  console.error(`Packaging failed: ${error.message}`);
  process.exitCode = 1;
});
