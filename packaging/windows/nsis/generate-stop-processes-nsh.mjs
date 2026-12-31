// Generates stop-processes.nsh from stop-processes.ps1.
// Usage: node packaging/windows/nsis/generate-stop-processes-nsh.mjs
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const scriptPath = path.join(here, "stop-processes.ps1");
const outPath = path.join(here, "stop-processes.nsh");

const src = fs.readFileSync(scriptPath, "utf8").replace(/\r\n/g, "\n").split("\n");
if (src[src.length - 1] === "") src.pop();

const out = [];
out.push("; Auto-generated from stop-processes.ps1 by generate-stop-processes-nsh.mjs.");
out.push("; Do not edit by hand: change the .ps1 file and re-run the generator.");
out.push(";");
out.push("; QV_STOP_PROCESSES_IN_DIR stops only qxray/qv2ray/xray/v2ray/wv2ray processes whose");
out.push("; ExecutablePath is inside DIR, so other installations are left untouched.");
out.push("; ID must be unique for every insertion site within installer/uninstaller code.");
out.push("!ifndef QV_STOP_PROCESSES_NSH");
out.push("!define QV_STOP_PROCESSES_NSH");
out.push("");
out.push("!macro QV_STOP_PROCESSES_IN_DIR DIR ID");
out.push("  Push $0");
out.push("  Push $1");
out.push('  StrCpy $0 "${DIR}"');
out.push('  StrCmp $0 "" qv_sp_done_${ID}');
out.push(`  FileOpen $1 "$TEMP\\qxray-stop-processes.ps1" w`);
for (const line of src) {
  out.push(`  FileWrite $1 "${line.replace(/\$/g, "$$$$")}$\\r$\\n"`);
}
out.push("  FileClose $1");
out.push(
  "  nsExec::ExecToLog 'powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"$TEMP\\qxray-stop-processes.ps1\" \"$0\"'",
);
out.push("  Pop $1");
out.push('  Delete "$TEMP\\qxray-stop-processes.ps1"');
out.push("  Goto qv_sp_exit_${ID}");
out.push("qv_sp_done_${ID}:");
out.push("  Pop $1");
out.push("qv_sp_exit_${ID}:");
out.push("  Pop $0");
out.push("!macroend");
out.push("");
out.push("!endif");
fs.writeFileSync(outPath, out.join("\n") + "\n");
