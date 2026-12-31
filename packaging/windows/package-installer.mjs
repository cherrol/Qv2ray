#!/usr/bin/env node
// Build the Windows x64 installer from the verified portable staging tree.
// CPack supplies the payload, shortcuts and uninstaller. Its generated NSIS
// script is augmented with in-place upgrade (uninstall the previous package,
// wait for it to finish, then install into the original directory), per-user
// configuration migration and a default-on desktop shortcut option before the
// final installer is compiled.

import { createHash } from "node:crypto";
import {
  copyFileSync,
  existsSync,
  mkdirSync,
  mkdtempSync,
  readFileSync,
  rmdirSync,
  rmSync,
  statSync,
  writeFileSync,
} from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { fileURLToPath } from "node:url";
import { signInstaller, signingThumbprint } from "./installer-signing.mjs";

const scriptDir = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(scriptDir, "..", "..");
const upgradeNsh = path.join(scriptDir, "nsis", "upgrade.nsh");
const configScript = path.join(scriptDir, "nsis", "preserve-config.ps1");

function defaultVersion() {
  const version = readFileSync(path.join(repoRoot, "makespec", "VERSION"), "utf8").trim();
  const suffix = readFileSync(path.join(repoRoot, "makespec", "VERSIONSUFFIX"), "utf8").trim();
  return `${version}${suffix}`;
}

function parseArgs(argv) {
  const options = {
    version: defaultVersion(),
    work: path.join(repoRoot, "build", "installer-work"),
    cpack: process.env.qxray_CPACK,
    makensis: process.env.qxray_MAKENSIS,
  };
  const valueFor = (flag, value) => {
    if (!value || value.startsWith("--"))
      throw new Error(`Missing value for ${flag}`);
    return path.resolve(value);
  };
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    if (arg === "--version") options.version = argv[++i];
    else if (arg === "--work") options.work = valueFor(arg, argv[++i]);
    else if (arg === "--output") options.output = valueFor(arg, argv[++i]);
    else if (arg === "--stage") options.stage = valueFor(arg, argv[++i]);
    else if (arg === "--require-signature") options.requireSignature = true;
    else if (arg === "--sign-existing") options.existing = valueFor(arg, argv[++i]);
    else if (arg === "--cpack") options.cpack = valueFor(arg, argv[++i]);
    else if (arg === "--makensis") options.makensis = valueFor(arg, argv[++i]);
    else if (arg === "--help" || arg === "-h") {
      console.log(
        [
          "Usage: node packaging/windows/package-installer.mjs [options]",
          "  --version <version>   Package version (default: makespec/VERSION + VERSIONSUFFIX)",
          "  --stage <dir>         Portable staging tree (default: build/portable-staging/qxray-<version>-Windows-x64)",
          "  --work <dir>          Installer work directory (default: build/installer-work)",
          "  --output <dir>        Artifact directory (default: build/artifacts)",
          "  --require-signature   Fail unless QXRAY_SIGNING_THUMBPRINT is configured",
          "  --sign-existing <exe> Check an existing installer and .sha256, then sign a copy (default: adjacent signed/)",
          "  --cpack <exe>         CPack executable (or set qxray_CPACK)",
          "  --makensis <exe>      NSIS compiler (or set qxray_MAKENSIS)",
        ].join("\n"),
      );
      process.exit(0);
    } else throw new Error(`Unknown argument: ${arg}`);
  }
  if (!options.version) throw new Error("Package version must not be empty");
  options.output ??= options.existing
    ? path.join(path.dirname(options.existing), "signed")
    : path.join(repoRoot, "build", "artifacts");
  options.stage ??= path.join(repoRoot, "build", "portable-staging", `qxray-${options.version}-Windows-x64`);
  return options;
}

function firstExisting(candidates) {
  return candidates.find((candidate) => candidate && existsSync(candidate));
}

function run(executable, args, options = {}) {
  const result = spawnSync(executable, args, { stdio: "inherit", ...options });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`${path.basename(executable)} exited with code ${result.status}`);
}

function cmakeString(value) {
  return `"${String(value).replace(/\\/g, "/").replace(/"/g, '\\"')}"`;
}

function sha256File(file) {
  return createHash("sha256").update(readFileSync(file)).digest("hex");
}

function publishInstaller(file, output, thumbprint) {
  if (thumbprint) signInstaller(file, thumbprint);
  else console.warn("[installer] Unsigned build. Set QXRAY_SIGNING_THUMBPRINT to sign before distribution.");

  mkdirSync(output, { recursive: true });
  const artifact = path.join(output, path.basename(file));
  copyFileSync(file, artifact);
  const digest = sha256File(artifact);
  writeFileSync(`${artifact}.sha256`, `${digest}  ${path.basename(artifact)}\n`, "utf8");
  console.log(`\nPackaged ${path.basename(artifact)}`);
  console.log(`  Size: ${statSync(artifact).size} bytes`);
  console.log(`  SHA-256: ${digest}`);
  console.log(`  Artifact: ${artifact}`);
}

function signExistingInstaller(source, output, thumbprint) {
  const name = path.basename(source);
  if (!/^qxray-\d+\.\d+\.\d+[\w.+-]*-Windows-x64-Installer\.exe$/i.test(name))
    throw new Error("Expected a qxray Windows x64 installer");
  if (path.relative(path.dirname(source), output) === "") throw new Error("Choose a separate output directory for the signed copy");
  const checksum = readFileSync(`${source}.sha256`, "utf8").trim();
  const tempRoot = path.join(repoRoot, ".tmp");
  mkdirSync(tempRoot, { recursive: true });
  const dir = mkdtempSync(path.join(tempRoot, "sign-installer-"));
  const copy = path.join(dir, name);
  try {
    copyFileSync(source, copy);
    if (checksum !== `${sha256File(copy)}  ${name}`) throw new Error("Installer SHA-256 mismatch. Refusing to sign.");
    publishInstaller(copy, output, thumbprint);
  } finally {
    rmSync(copy, { force: true });
    rmdirSync(dir);
  }
}

function main() {
  const options = parseArgs(process.argv.slice(2));
  const thumbprint = signingThumbprint(options.requireSignature || Boolean(options.existing));
  if (options.existing) return signExistingInstaller(options.existing, options.output, thumbprint);
  const cpack = firstExisting([
    options.cpack,
    path.join(repoRoot, "build", "pinned-tools", "cmake", "data", "bin", "cpack.exe"),
    "C:/Program Files/CMake/bin/cpack.exe",
  ]);
  const makensis = firstExisting([
    options.makensis,
    path.join(repoRoot, "build", "tools", "nsis-3.13", "makensis.exe"),
    "C:/Program Files (x86)/NSIS/makensis.exe",
  ]);
  if (!cpack) throw new Error("CPack was not found. Pass --cpack or set qxray_CPACK.");
  if (!makensis) throw new Error("makensis was not found. Pass --makensis or set qxray_MAKENSIS.");
  if (!existsSync(options.stage)) throw new Error(`Portable staging directory not found: ${options.stage}`);
  if (!existsSync(path.join(options.stage, "qxray.exe"))) throw new Error("Portable staging is missing qxray.exe");
  if (existsSync(path.join(options.stage, "config"))) throw new Error("Portable staging must not contain a private config directory");
  if (!existsSync(upgradeNsh)) throw new Error(`Upgrade script not found: ${upgradeNsh}`);
  if (!existsSync(configScript)) throw new Error(`Configuration helper not found: ${configScript}`);

  const numeric = options.version.match(/^(\d+)\.(\d+)\.(\d+)/);
  if (!numeric) throw new Error(`Unsupported package version: ${options.version}`);
  const packageName = "qxray";
  const packageFileName = `${packageName}-${options.version}-Windows-x64-Installer`;
  const icon = path.join(repoRoot, "assets", "icons", "qxray.ico");
  const license = path.join(repoRoot, "LICENSE");
  if (!existsSync(icon) || !existsSync(license)) throw new Error("Installer icon or LICENSE is missing");

  rmSync(options.work, { recursive: true, force: true });
  mkdirSync(options.work, { recursive: true });
  const tempDir = path.join(options.work, "tmp");
  mkdirSync(tempDir, { recursive: true });
  const buildEnv = {
    ...process.env,
    TEMP: tempDir,
    TMP: tempDir,
    PATH: `${path.dirname(makensis)};${path.dirname(cpack)};${process.env.PATH ?? ""}`,
  };

  // CPack's own uninstall-before-install prompt only handles a subset of old
  // installations. Disable it; upgrade.nsh performs detection, migration,
  // synchronous uninstallation and in-place installation itself.
  const stopProcessesNsh = path.join(scriptDir, "nsis", "stop-processes.nsh");
  if (!existsSync(stopProcessesNsh)) throw new Error(`Process stop script not found: ${stopProcessesNsh}`);
  const cpackConfig = path.join(options.work, "CPackConfig.cmake");
  const lines = [
    "# Generated by packaging/windows/package-installer.mjs",
    'set(CPACK_GENERATOR "NSIS")',
    `set(CPACK_PACKAGE_NAME ${cmakeString(packageName)})`,
    'set(CPACK_PACKAGE_VENDOR "qxray Development Group")',
    `set(CPACK_PACKAGE_VERSION ${cmakeString(options.version)})`,
    `set(CPACK_PACKAGE_VERSION_MAJOR ${cmakeString(numeric[1])})`,
    `set(CPACK_PACKAGE_VERSION_MINOR ${cmakeString(numeric[2])})`,
    `set(CPACK_PACKAGE_VERSION_PATCH ${cmakeString(numeric[3])})`,
    'set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Cross-platform Xray/V2Ray client written in Qt.")',
    'set(CPACK_PACKAGE_DESCRIPTION "Cross-platform Xray/V2Ray Client written in Qt.")',
    'set(CPACK_PACKAGE_HOMEPAGE_URL "https://qxray.net")',
    `set(CPACK_PACKAGE_ICON ${cmakeString(icon)})`,
    `set(CPACK_RESOURCE_FILE_LICENSE ${cmakeString(license)})`,
    `set(CPACK_PACKAGE_FILE_NAME ${cmakeString(packageFileName)})`,
    `set(CPACK_PACKAGE_INSTALL_DIRECTORY ${cmakeString("qxray")})`,
    `set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY ${cmakeString("qxray")})`,
    'set(CPACK_PACKAGE_EXECUTABLES "qxray" "qxray")',
    'set(CPACK_CREATE_DESKTOP_LINKS "qxray")',
    `set(CPACK_NSIS_DISPLAY_NAME ${cmakeString("qxray")})`,
    `set(CPACK_NSIS_PACKAGE_NAME ${cmakeString("qxray")})`,
    'set(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")',
    `set(CPACK_NSIS_MUI_ICON ${cmakeString(icon)})`,
    `set(CPACK_NSIS_MUI_UNIICON ${cmakeString(icon)})`,
    'set(CPACK_NSIS_CONTACT "https://github.com/qxray/qxray")',
    'set(CPACK_NSIS_HELP_LINK "https://qxray.net")',
    'set(CPACK_NSIS_URL_INFO_ABOUT "https://github.com/qxray/qxray")',
    `set(CPACK_NSIS_UNINSTALL_NAME ${cmakeString("Uninstall")})`,
    'set(CPACK_NSIS_EXECUTABLES_DIRECTORY ".")',
    'set(CPACK_NSIS_INSTALLED_ICON_NAME "qxray.exe")',
    "set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL OFF)",
    // CMake only extracts NSIS.InstallOptions.ini (which carries both the PATH
    // choices and the desktop shortcut checkbox) when MODIFY_PATH is ON. Its
    // generated PATH choices still default to "Do not add to PATH"; keeping
    // this ON makes the options page readable during interactive and silent
    // installs. The desktop checkbox default is corrected below.
    "set(CPACK_NSIS_MODIFY_PATH ON)",
    'set(CPACK_NSIS_COMPRESSOR "lzma")',
    'set(CPACK_NSIS_EXTRA_PREINSTALL_COMMANDS [=[',
    `  !include "${stopProcessesNsh}"`,
    '  !insertmacro QV_STOP_PROCESSES_IN_DIR "$INSTDIR" preinstall',
    "]=])",
    "set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS [=[",
    '  !insertmacro QV_STOP_PROCESSES_IN_DIR "$INSTDIR" uninstall',
    "]=])",
    'set(CPACK_INSTALL_CMAKE_PROJECTS "")',
    `set(CPACK_INSTALLED_DIRECTORIES ${cmakeString(`${options.stage};/`)})`,
    "set(CPACK_VERBATIM_VARIABLES YES)",
    "",
  ];
  writeFileSync(cpackConfig, lines.join("\n"), "utf8");

  console.log(`[installer] Staging with CPack: ${options.stage}`);
  run(cpack, ["-G", "NSIS", "-C", "Release", "--config", cpackConfig], {
    cwd: options.work,
    env: buildEnv,
  });

  const nsisDir = path.join(options.work, "_CPack_Packages", "NSIS");
  const projectNsi = path.join(nsisDir, "project.nsi");
  const installOptionsIni = path.join(nsisDir, "NSIS.InstallOptions.ini");
  const firstExe = path.join(nsisDir, `${packageFileName}.exe`);
  if (!existsSync(projectNsi) || !existsSync(firstExe) || !existsSync(installOptionsIni))
    throw new Error("CPack did not produce the expected NSIS project, options and installer");

  // CPack generates the desktop shortcut checkbox with State=0 (unchecked).
  // A normal "Next, Next, Install" or silent install therefore leaves no
  // shortcut on the desktop. Enable it by default while keeping it optional
  // for users who explicitly clear the checkbox.
  const optionsIni = readFileSync(installOptionsIni, "utf8");
  if (!/^Text=Create qxray Desktop Icon\r?$/m.test(optionsIni))
    throw new Error("Generated NSIS desktop shortcut option has an unexpected label");
  const desktopState = /(^\[Field 5\]\r?\n[\s\S]*?^State=)([01])(\r?$)/m;
  if (!desktopState.test(optionsIni)) throw new Error("Generated NSIS desktop shortcut option has an unexpected layout");
  const checkedOptionsIni = optionsIni.replace(desktopState, (_match, prefix, _state, lineEnd) => `${prefix}1${lineEnd}`);
  if (!/^\[Field 5\]\r?\n[\s\S]*?^State=1\r?$/m.test(checkedOptionsIni))
    throw new Error("Failed to enable the qxray desktop shortcut by default");
  if (checkedOptionsIni !== optionsIni) writeFileSync(installOptionsIni, checkedOptionsIni, "utf8");

  let nsi = readFileSync(projectNsi, "utf8");
  const original = nsi;
  const eol = nsi.includes("\r\n") ? "\r\n" : "\n";
  const countMatches = (text, regex) => (text.match(regex) || []).length;

  if (countMatches(nsi, /^Function \.onInit\s*$/gm) !== 1) throw new Error("Generated NSIS has an unexpected .onInit layout");
  if (countMatches(nsi, /^Section "-Core installation"\s*$/gm) !== 1) throw new Error("Generated NSIS has an unexpected install section layout");
  if (countMatches(nsi, /^  !insertmacro MUI_PAGE_DIRECTORY\s*$/gm) !== 1)
    throw new Error("Generated NSIS has an unexpected directory page layout");
  if (countMatches(nsi, /^  File \/r "\$\{INST_DIR\}\\?\*\.\*"\s*$/gm) !== 1)
    throw new Error("Generated NSIS has an unexpected payload copy layout");
  if (!nsi.includes('StrCmp "OFF" "ON" 0 inst')) throw new Error("CPack's built-in uninstall prompt is not disabled");
  if (!nsi.includes('!insertmacro MUI_INSTALLOPTIONS_EXTRACT "NSIS.InstallOptions.ini"'))
    throw new Error("Generated NSIS does not extract the install options on startup");
  if (countMatches(nsi, /^\s+CreateShortCut "\$DESKTOP\\qxray\.lnk" "\$INSTDIR\\\.\\qxray\.exe"\s*$/gm) !== 1)
    throw new Error("Generated NSIS is missing the qxray desktop shortcut command");

  const upgradeText =
    `!define QXRAY_CONFIG_SCRIPT "${configScript}"\n` +
    readFileSync(stopProcessesNsh, "utf8").replace(/\r\n/g, "\n") +
    "\n" +
    readFileSync(upgradeNsh, "utf8").replace(/\r\n/g, "\n");
  if (
    !upgradeText.includes("Function qxrayDetectExistingInstall") ||
    !upgradeText.includes("Function qxraySkipDirectoryPageForUpgrade") ||
    !upgradeText.includes("Function qxrayPrepareInstall") ||
    !upgradeText.includes("ExecWait '\"$QvOldInstallDir\\Uninstall.exe\" /S _?=$QvOldInstallDir'")
  )
    throw new Error("Upgrade script is incomplete");

  // An in-place upgrade must stay in the original installation directory, so
  // its directory page is skipped. New installations still show the page.
  nsi = nsi.replace(
    /^(  !insertmacro MUI_PAGE_DIRECTORY\s*)$/m,
    `  !define MUI_PAGE_CUSTOMFUNCTION_PRE qxraySkipDirectoryPageForUpgrade${eol}$1`,
  );
  if (!nsi.includes("MUI_PAGE_CUSTOMFUNCTION_PRE qxraySkipDirectoryPageForUpgrade"))
    throw new Error("Failed to instrument the install directory page");

  nsi = nsi.replace(/^Function \.onInit\s*$/m, `${upgradeText.replace(/\n/g, eol)}${eol}Function .onInit${eol}  Call qxrayDetectExistingInstall`);
  // CPack stops processes in $INSTDIR before the payload step. Run migration,
  // old-package uninstallation and cleanup after that, but before the new
  // payload is copied into the original installation folder.
  nsi = nsi.replace(/^(  File \/r "\$\{INST_DIR\}\\\*\.\*"\s*)$/m, `  Call qxrayPrepareInstall${eol}$1`);
  if (!nsi.includes("Call qxrayPrepareInstall")) throw new Error("Failed to instrument the payload step");
  if (nsi === original) throw new Error("Generated NSIS was not changed");
  writeFileSync(path.join(nsisDir, "project.original.nsi"), original, "utf8");
  writeFileSync(projectNsi, nsi, "utf8");

  console.log("[installer] Compiling installer with automatic upgrade support");
  rmSync(firstExe, { force: true });
  // NSIS resolves its stubs and plugins relative to the compiler directory.
  run(makensis, ["/V2", projectNsi], { cwd: nsisDir, env: buildEnv, maxBuffer: 64 * 1024 * 1024 });
  if (!existsSync(firstExe)) throw new Error("makensis did not produce the installer executable");

  // Only this second makensis pass has the upgrade and migration logic.
  publishInstaller(firstExe, options.output, thumbprint);
  console.log(`  Patched script: ${projectNsi}`);
}

try {
  main();
} catch (error) {
  console.error(`[installer] ${error.message}`);
  process.exit(1);
}
