import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmdirSync, rmSync, writeFileSync } from "node:fs";
import path from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";
import { signingThumbprint } from "./installer-signing.mjs";

const packager = fileURLToPath(new URL("./package-installer.mjs", import.meta.url));
const thumbprint = "aB01".repeat(10);
const name = "qxray-0.0.1-Windows-x64-Installer.exe";
const checksum = (data) => `${createHash("sha256").update(data).digest("hex")}  ${name}\n`;

// Intercept SignTool only in the CLI subprocess. No SDK or certificate is needed.
const mock = `
  import childProcess from "node:child_process";
  import { appendFileSync, readFileSync } from "node:fs";
  import { syncBuiltinESMExports } from "node:module";
  childProcess.execFileSync = (tool, args) => {
    console.log(JSON.stringify(args.slice(0, -1)));
    if (args[0] === "sign") appendFileSync(args.at(-1), "-signed");
    if (args[0] === "verify" && readFileSync(args.at(-1), "utf8") !== "original-signed")
      throw new Error("wrong file passed to verify");
    if (args[0] === process.env.FAIL_AT) throw new Error("failed " + args[0]);
  };
  syncBuiltinESMExports();
`;

function run(args, identity = "", failAt = "") {
  const preload = "data:text/javascript," + encodeURIComponent(mock);
  const result = spawnSync(process.execPath, ["--import", preload, packager, ...args], {
    encoding: "utf8",
    env: {
      ...process.env,
      QXRAY_SIGNING_THUMBPRINT: identity,
      QXRAY_SIGNTOOL: packager,
      QXRAY_TIMESTAMP_URL: "https://timestamp.invalid",
      FAIL_AT: failAt,
    },
  });
  if (result.error) throw result.error;
  return result;
}

test("thumbprints tolerate Windows clipboard formatting and reject malformed values", () => {
  assert.equal(signingThumbprint(false, ""), undefined);
  assert.equal(signingThumbprint(true, "\u200e" + thumbprint.match(/../g).join(" ")), thumbprint);
  for (const value of [" ", thumbprint.slice(1), thumbprint + "a", "g".repeat(40)])
    assert.throws(() => signingThumbprint(false, value), /QXRAY_SIGNING_THUMBPRINT/);
});

test("both signing modes require a certificate before accessing build inputs", () => {
  for (const args of [["--require-signature", "--stage", packager], ["--sign-existing", name]]) {
    const result = run(args);
    assert.equal(result.status, 1);
    assert.match(result.stderr, /QXRAY_SIGNING_THUMBPRINT/);
  }
});

function fixture(t) {
  const root = fileURLToPath(new URL("../../.tmp/", import.meta.url));
  mkdirSync(root, { recursive: true });
  const dir = mkdtempSync(path.join(root, "test-signing-"));
  const source = path.join(dir, name);
  const output = path.join(dir, "signed", name);
  writeFileSync(source, "original");
  writeFileSync(source + ".sha256", checksum("original"));
  t.after(() => {
    for (const file of [source, output]) {
      rmSync(file, { force: true });
      rmSync(file + ".sha256", { force: true });
    }
    if (existsSync(path.dirname(output))) rmdirSync(path.dirname(output));
    rmdirSync(dir);
  });
  return { source, output };
}

test("a mismatched checksum blocks signing", (t) => {
  const { source, output } = fixture(t);
  writeFileSync(source, "changed");
  const result = run(["--sign-existing", source], thumbprint);
  assert.equal(result.status, 1);
  assert.match(result.stderr, /SHA-256 mismatch/);
  assert.doesNotMatch(result.stdout, /"sign"/);
  assert.equal(existsSync(output), false);
});

test("signing an existing package cannot overwrite the input directory", (t) => {
  const { source } = fixture(t);
  const result = run(["--sign-existing", source, "--output", path.dirname(source)], thumbprint);
  assert.equal(result.status, 1);
  assert.match(result.stderr, /separate output directory/);
  assert.equal(readFileSync(source, "utf8"), "original");
  assert.equal(readFileSync(source + ".sha256", "utf8"), checksum("original"));
});

for (const step of ["sign", "verify"]) {
  test(`SignTool ${step} failure prevents publication`, (t) => {
    const { source, output } = fixture(t);
    const result = run(["--sign-existing", source], thumbprint, step);
    assert.equal(result.status, 1);
    assert.match(result.stderr, new RegExp("failed " + step));
    assert.equal(existsSync(output), false);
    assert.equal(existsSync(output + ".sha256"), false);
    assert.equal(readFileSync(source, "utf8"), "original");
  });
}

test("sign and verify a copy before publishing its updated checksum", (t) => {
  const { source, output } = fixture(t);
  const result = run(["--sign-existing", source], thumbprint);
  assert.equal(result.status, 0, result.stderr);
  const calls = result.stdout.split(/\r?\n/).filter((line) => line.startsWith('["')).map((line) => JSON.parse(line));
  assert.deepEqual(calls, [
    ["sign", "/sha1", thumbprint, "/fd", "SHA256", "/tr", "https://timestamp.invalid", "/td", "SHA256", "/d", "qxray"],
    ["verify", "/pa", "/all", "/tw"],
  ]);
  assert.equal(readFileSync(source, "utf8"), "original");
  assert.equal(readFileSync(source + ".sha256", "utf8"), checksum("original"));
  assert.equal(readFileSync(output, "utf8"), "original-signed");
  assert.equal(readFileSync(output + ".sha256", "utf8"), checksum("original-signed"));
});
