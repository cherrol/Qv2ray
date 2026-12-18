#!/usr/bin/env node
// Build the Windows x64 installer from the verified portable staging tree.
// CPack supplies the payload, shortcuts and uninstaller. Its generated NSIS
// script is augmented with in-place upgrade, per-user configuration migration
// and a default-on desktop shortcut option before the final installer is
// compiled.

import { createHash } from "node:crypto";
import {
  copyFileSync,
  existsSync,
  mkdirSync,
  readFileSync,
  rmSync,
  statSync,
  writeFileSync,
} from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { fileURLToPath } from "node:url";

const scriptDir = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(scriptDir, "..", "..");
const upgradeNsh = path.join(scriptDir, "nsis", "upgrade.nsh");

function defaultVersion() {
  const version = readFileSync(path.join(repoRoot, "makespec", "VERSION"), "utf8").trim();
  const suffix = readFileSync(path.join(repoRoot, "makespec", "VERSIONSUFFIX"), "utf8").trim();
  return `${version}${suffix}`;
}

function parseArgs(argv) {
  const options = {
    version: defaultVersion(),
    work: path.join(repoRoot, "build", "installer-work"),
    output: path.join(repoRoot, "build", "artifacts"),
    cpack: process.env.QV2RAY_CPACK,
    makensis: process.env.QV2RAY_MAKENSIS,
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
    else if (arg === "--cpack") options.cpack = valueFor(arg, argv[++i]);
    else if (arg === "--makensis") options.makensis = valueFor(arg, argv[++i]);
    else if (arg === "--help" || arg === "-h") {
      console.log(
        [
          "Usage: node packaging/windows/package-installer.mjs [options]",
          "  --version <version>   Package version (default: makespec/VERSION + VERSIONSUFFIX)",
          "  --stage <dir>         Portable staging tree (default: build/portable-staging/Qv2ray-<version>-Windows-x64)",
          "  --work <dir>          Installer work directory (default: build/installer-work)",
          "  --output <dir>        Artifact directory (default: build/artifacts)",
          "  --cpack <exe>         CPack executable (or set QV2RAY_CPACK)",
          "  --makensis <exe>      NSIS compiler (or set QV2RAY_MAKENSIS)",
        ].join("\n"),
      );
      process.exit(0);
    } else throw new Error(`Unknown argument: ${arg}`);
  }
  if (!options.version) throw new Error("Package version must not be empty");
  options.stage ??= path.join(repoRoot, "build", "portable-staging", `Qv2ray-${options.version}-Windows-x64`);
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

function main() {
  const options = parseArgs(process.argv.slice(2));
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
  if (!cpack) throw new Error("CPack was not found. Pass --cpack or set QV2RAY_CPACK.");
  if (!makensis) throw new Error("makensis was not found. Pass --makensis or set QV2RAY_MAKENSIS.");
  if (!existsSync(options.stage)) throw new Error(`Portable staging directory not found: ${options.stage}`);
  if (!existsSync(path.join(options.stage, "qv2ray.exe"))) throw new Error("Portable staging is missing qv2ray.exe");
  if (existsSync(path.join(options.stage, "config"))) throw new Error("Portable staging must not contain a private config directory");
  if (!existsSync(upgradeNsh)) throw new Error(`Upgrade script not found: ${upgradeNsh}`);

  const numeric = options.version.match(/^(\d+)\.(\d+)\.(\d+)/);
  if (!numeric) throw new Error(`Unsupported package version: ${options.version}`);
  const packageName = "Qv2ray";
  const packageFileName = `${packageName}-${options.version}-Windows-x64-Setup`;
  const icon = path.join(repoRoot, "assets", "icons", "qv2ray.ico");
  const license = path.join(repoRoot, "LICENSE");
  if (!existsSync(icon) || !existsSync(license)) throw new Error("Installer icon or LICENSE is missing");

  rmSync(options.work, { recursive: true, force: true });
  mkdirSync(options.work, { recursive: true });
  const tempDir = path.join(options.work, "tmp");
  mkdirSync(tempDir, { recursive: true });
  mkdirSync(options.output, { recursive: true });
  const buildEnv = {
    ...process.env,
    TEMP: tempDir,
    TMP: tempDir,
    PATH: `${path.dirname(makensis)};${path.dirname(cpack)};${process.env.PATH ?? ""}`,
  };

  // CPack's own uninstall-before-install prompt only handles a subset of old
  // installations. Disable it; upgrade.nsh performs detection, migration and
  // cleanup atomically before the standard payload is written.
  const cpackConfig = path.join(options.work, "CPackConfig.cmake");
  const lines = [
    "# Generated by packaging/windows/package-installer.mjs",
    'set(CPACK_GENERATOR "NSIS")',
    `set(CPACK_PACKAGE_NAME ${cmakeString(packageName)})`,
    'set(CPACK_PACKAGE_VENDOR "Qv2ray Development Group")',
    `set(CPACK_PACKAGE_VERSION ${cmakeString(options.version)})`,
    `set(CPACK_PACKAGE_VERSION_MAJOR ${cmakeString(numeric[1])})`,
    `set(CPACK_PACKAGE_VERSION_MINOR ${cmakeString(numeric[2])})`,
    `set(CPACK_PACKAGE_VERSION_PATCH ${cmakeString(numeric[3])})`,
    'set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Cross-platform Xray/V2Ray client written in Qt.")',
    'set(CPACK_PACKAGE_DESCRIPTION "Cross-platform Xray/V2Ray Client written in Qt.")',
    'set(CPACK_PACKAGE_HOMEPAGE_URL "https://qv2ray.net")',
    `set(CPACK_PACKAGE_ICON ${cmakeString(icon)})`,
    `set(CPACK_RESOURCE_FILE_LICENSE ${cmakeString(license)})`,
    `set(CPACK_PACKAGE_FILE_NAME ${cmakeString(packageFileName)})`,
    `set(CPACK_PACKAGE_INSTALL_DIRECTORY ${cmakeString("Qv2ray")})`,
    `set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY ${cmakeString("Qv2ray")})`,
    'set(CPACK_PACKAGE_EXECUTABLES "qv2ray" "Qv2ray")',
    'set(CPACK_CREATE_DESKTOP_LINKS "qv2ray")',
    `set(CPACK_NSIS_DISPLAY_NAME ${cmakeString("Qv2ray")})`,
    `set(CPACK_NSIS_PACKAGE_NAME ${cmakeString("Qv2ray")})`,
    'set(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")',
    `set(CPACK_NSIS_MUI_ICON ${cmakeString(icon)})`,
    `set(CPACK_NSIS_MUI_UNIICON ${cmakeString(icon)})`,
    'set(CPACK_NSIS_CONTACT "https://github.com/Qv2ray/Qv2ray")',
    'set(CPACK_NSIS_HELP_LINK "https://qv2ray.net")',
    'set(CPACK_NSIS_URL_INFO_ABOUT "https://github.com/Qv2ray/Qv2ray")',
    `set(CPACK_NSIS_UNINSTALL_NAME ${cmakeString("Uninstall")})`,
    'set(CPACK_NSIS_EXECUTABLES_DIRECTORY ".")',
    'set(CPACK_NSIS_INSTALLED_ICON_NAME "qv2ray.exe")',
    "set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL OFF)",
    // CMake only extracts NSIS.InstallOptions.ini (which carries both the PATH
    // choices and the desktop shortcut checkbox) when MODIFY_PATH is ON. Its
    // generated PATH choices still default to "Do not add to PATH"; keeping
    // this ON makes the options page readable during interactive and silent
    // installs. The desktop checkbox default is corrected below.
    "set(CPACK_NSIS_MODIFY_PATH ON)",
    'set(CPACK_NSIS_COMPRESSOR "lzma")',
    'set(CPACK_NSIS_EXTRA_PREINSTALL_COMMANDS [=[',
    "  nsExec::ExecToLog 'taskkill /f /im qv2ray.exe'",
    "  nsExec::ExecToLog 'taskkill /f /im v2ray.exe'",
    "  nsExec::ExecToLog 'taskkill /f /im wv2ray.exe'",
    "  nsExec::ExecToLog 'taskkill /f /im xray.exe'",
    "]=])",
    "set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS [=[",
    "  nsExec::ExecToLog 'taskkill /f /im qv2ray.exe'",
    "  nsExec::ExecToLog 'taskkill /f /im v2ray.exe'",
    "  nsExec::ExecToLog 'taskkill /f /im wv2ray.exe'",
    "  nsExec::ExecToLog 'taskkill /f /im xray.exe'",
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
  if (!/^Text=Create Qv2ray Desktop Icon\r?$/m.test(optionsIni))
    throw new Error("Generated NSIS desktop shortcut option has an unexpected label");
  const desktopState = /(^\[Field 5\]\r?\n[\s\S]*?^State=)([01])(\r?$)/m;
  if (!desktopState.test(optionsIni)) throw new Error("Generated NSIS desktop shortcut option has an unexpected layout");
  const checkedOptionsIni = optionsIni.replace(desktopState, (_match, prefix, _state, lineEnd) => `${prefix}1${lineEnd}`);
  if (!/^\[Field 5\]\r?\n[\s\S]*?^State=1\r?$/m.test(checkedOptionsIni))
    throw new Error("Failed to enable the Qv2ray desktop shortcut by default");
  if (checkedOptionsIni !== optionsIni) writeFileSync(installOptionsIni, checkedOptionsIni, "utf8");

  let nsi = readFileSync(projectNsi, "utf8");
  const original = nsi;
  const eol = nsi.includes("\r\n") ? "\r\n" : "\n";
  const countMatches = (text, regex) => (text.match(regex) || []).length;

  if (countMatches(nsi, /^Function \.onInit\s*$/gm) !== 1) throw new Error("Generated NSIS has an unexpected .onInit layout");
  if (countMatches(nsi, /^Section "-Core installation"\s*$/gm) !== 1) throw new Error("Generated NSIS has an unexpected install section layout");
  if (countMatches(nsi, /^  File \/r "\$\{INST_DIR\}\\?\*\.\*"\s*$/gm) !== 1)
    throw new Error("Generated NSIS has an unexpected payload copy layout");
  if (!nsi.includes('StrCmp "OFF" "ON" 0 inst')) throw new Error("CPack's built-in uninstall prompt is not disabled");
  if (!nsi.includes('!insertmacro MUI_INSTALLOPTIONS_EXTRACT "NSIS.InstallOptions.ini"'))
    throw new Error("Generated NSIS does not extract the install options on startup");
  if (countMatches(nsi, /^\s+CreateShortCut "\$DESKTOP\\Qv2ray\.lnk" "\$INSTDIR\\\.\\qv2ray\.exe"\s*$/gm) !== 1)
    throw new Error("Generated NSIS is missing the Qv2ray desktop shortcut command");

  const upgradeText = readFileSync(upgradeNsh, "utf8").replace(/\r\n/g, "\n");
  if (!upgradeText.includes("Function Qv2rayDetectExistingInstall") || !upgradeText.includes("Function Qv2rayPrepareInstall"))
    throw new Error("Upgrade script is incomplete");

  nsi = nsi.replace(/^Function \.onInit\s*$/m, `${upgradeText.replace(/\n/g, eol)}${eol}Function .onInit${eol}  Call Qv2rayDetectExistingInstall`);
  // CPack stops the old processes before the payload step. Run user config
  // migration and old-tree cleanup after those taskkill calls, but before the
  // new payload is copied into the (possibly recreated) installation folder.
  nsi = nsi.replace(/^(  File \/r "\$\{INST_DIR\}\\\*\.\*"\s*)$/m, `  Call Qv2rayPrepareInstall${eol}$1`);
  if (!nsi.includes("Call Qv2rayPrepareInstall")) throw new Error("Failed to instrument the payload step");
  if (nsi === original) throw new Error("Generated NSIS was not changed");
  writeFileSync(path.join(nsisDir, "project.original.nsi"), original, "utf8");
  writeFileSync(projectNsi, nsi, "utf8");

  console.log("[installer] Compiling installer with automatic upgrade support");
  rmSync(firstExe, { force: true });
  // NSIS resolves its stubs and plugins relative to the compiler directory.
  run(makensis, ["/V2", projectNsi], { cwd: nsisDir, env: buildEnv, maxBuffer: 64 * 1024 * 1024 });
  if (!existsSync(firstExe)) throw new Error("makensis did not produce the installer executable");

  const artifact = path.join(options.output, `${packageFileName}.exe`);
  copyFileSync(firstExe, artifact);
  const digest = sha256File(artifact);
  writeFileSync(`${artifact}.sha256`, `${digest}  ${path.basename(artifact)}\n`, "utf8");
  console.log(`\nPackaged ${path.basename(artifact)}`);
  console.log(`  Size: ${statSync(artifact).size} bytes`);
  console.log(`  SHA-256: ${digest}`);
  console.log(`  Artifact: ${artifact}`);
  console.log(`  Patched script: ${projectNsi}`);
}

try {
  main();
} catch (error) {
  console.error(`[installer] ${error.message}`);
  process.exit(1);
}
