import { execFileSync } from "node:child_process";
import { existsSync, readdirSync } from "node:fs";
import path from "node:path";

export function signingThumbprint(required, value = process.env.QXRAY_SIGNING_THUMBPRINT) {
  if (!value && !required) return undefined;
  // Windows certificate dialogs sometimes include spaces and a direction mark.
  const thumbprint = (value ?? "").replace(/[\s\u200e\u200f]/g, "");
  if (!/^[a-f0-9]{40}$/i.test(thumbprint))
    throw new Error("Set QXRAY_SIGNING_THUMBPRINT to the 40-digit hex thumbprint of a Windows code signing certificate.");
  return thumbprint;
}

function findSignTool() {
  if (process.env.QXRAY_SIGNTOOL) return path.resolve(process.env.QXRAY_SIGNTOOL);
  const bin = path.join(process.env["ProgramFiles(x86)"] ?? "C:/Program Files (x86)", "Windows Kits", "10", "bin");
  if (existsSync(bin)) {
    const versions = readdirSync(bin)
      .filter((name) => /^10\.0\.\d+\.\d+$/.test(name))
      .sort((a, b) => b.localeCompare(a, "en", { numeric: true }));
    for (const version of versions) {
      const tool = path.join(bin, version, "x64", "signtool.exe");
      if (existsSync(tool)) return tool;
    }
  }
  throw new Error("Install Windows SDK Signing Tools or set QXRAY_SIGNTOOL to signtool.exe.");
}

export function verifyInstaller(file, tool = findSignTool()) {
  // /tw turns a missing timestamp into a warning. execFileSync also rejects
  // SignTool's warning exit code (2), so a failed timestamp cannot pass.
  execFileSync(tool, ["verify", "/pa", "/all", "/tw", file], { stdio: "inherit" });
}

export function signInstaller(file, thumbprint) {
  const tool = findSignTool();
  // /sha1 selects a specific identity in CurrentUser\My. Both digests use SHA-256.
  const timestamp = process.env.QXRAY_TIMESTAMP_URL || "http://timestamp.digicert.com";
  console.log(`[installer] Signing ${path.basename(file)} with Authenticode`);
  execFileSync(tool, [
    "sign", "/sha1", thumbprint, "/fd", "SHA256", "/tr", timestamp, "/td", "SHA256", "/d", "qxray", file,
  ], { stdio: "inherit" });
  verifyInstaller(file, tool);
}
