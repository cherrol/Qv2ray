#!/usr/bin/env node
// Export the Visual Studio C++ developer environment to later GitHub Actions steps.
// This replaces ilammy/msvc-dev-cmd@v1, whose action metadata still requires Node 20.

import { execFileSync } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import {
  appendFileSync,
  existsSync,
  mkdtempSync,
  rmSync,
  writeFileSync,
} from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const ARCH_ALIASES = {
  amd64: 'x64',
  win32: 'x86',
  win64: 'x64',
  x86_64: 'x64',
  'x86-64': 'x64',
};
const PATH_LIKE_VARIABLES = new Set(['PATH', 'INCLUDE', 'LIB', 'LIBPATH']);

function findVcvarsAll() {
  const programFilesX86 = process.env['ProgramFiles(x86)'];
  const vswhere = programFilesX86
    ? join(programFilesX86, 'Microsoft Visual Studio', 'Installer', 'vswhere.exe')
    : null;

  if (vswhere && existsSync(vswhere)) {
    const installationPath = execFileSync(
      vswhere,
      [
        '-products', '*',
        '-latest',
        '-prerelease',
        '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
        '-property', 'installationPath',
      ],
      { encoding: 'utf8', windowsHide: true },
    )
      .trim()
      .split(/\r?\n/)
      .map((line) => line.trim())
      .find(Boolean);

    if (installationPath) {
      const vcvarsAll = join(installationPath, 'VC', 'Auxiliary', 'Build', 'vcvarsall.bat');
      if (existsSync(vcvarsAll)) {
        return { installationPath, vcvarsAll };
      }
    }
  }

  // Fallback for images where vswhere is unavailable or returned no C++ workload.
  for (const programFiles of [programFilesX86, process.env.ProgramFiles]) {
    if (!programFiles) continue;
    for (const edition of ['Enterprise', 'Professional', 'Community', 'BuildTools']) {
      const installationPath = join(programFiles, 'Microsoft Visual Studio', '2022', edition);
      const vcvarsAll = join(installationPath, 'VC', 'Auxiliary', 'Build', 'vcvarsall.bat');
      if (existsSync(vcvarsAll)) {
        return { installationPath, vcvarsAll };
      }
    }
  }

  throw new Error('Microsoft Visual Studio with the C++ toolset was not found');
}

function captureDeveloperEnvironment(vcvarsAll, arch) {
  const tempDir = mkdtempSync(join(tmpdir(), 'qv2ray-msvc-'));
  const script = join(tempDir, 'setup.cmd');
  try {
    writeFileSync(
      script,
      [
        '@echo off',
        'chcp 65001 >nul',
        `call "${vcvarsAll}" ${arch} >nul`,
        'if errorlevel 1 exit /b %errorlevel%',
        'set',
        '',
      ].join('\r\n'),
      'utf8',
    );
    return execFileSync(process.env.ComSpec || 'cmd.exe', ['/d', '/s', '/c', script], {
      encoding: 'utf8',
      maxBuffer: 16 * 1024 * 1024,
      windowsHide: true,
    });
  } finally {
    rmSync(tempDir, { recursive: true, force: true });
  }
}

function deduplicatePathEntries(value) {
  const seen = new Set();
  return value
    .split(';')
    .filter((entry) => {
      if (seen.has(entry)) return false;
      seen.add(entry);
      return true;
    })
    .join(';');
}

function main() {
  if (process.platform !== 'win32') {
    throw new Error('MSVC developer environment setup is only supported on Windows');
  }

  const requestedArch = process.argv[2] || 'x64';
  const arch = ARCH_ALIASES[requestedArch.toLowerCase()] || requestedArch;
  if (!/^[A-Za-z0-9_]+$/.test(arch)) {
    throw new Error(`Unsupported MSVC target architecture: ${requestedArch}`);
  }

  const githubEnv = process.env.GITHUB_ENV;
  if (!githubEnv) {
    throw new Error('GITHUB_ENV is not set; run this script from a GitHub Actions step');
  }

  const { installationPath, vcvarsAll } = findVcvarsAll();
  const output = captureDeveloperEnvironment(vcvarsAll, arch);
  const exported = [];

  for (const line of output.split(/\r?\n/)) {
    const separator = line.indexOf('=');
    if (separator <= 0) continue;

    const name = line.slice(0, separator);
    let value = line.slice(separator + 1);
    if (!name || name.startsWith('=') || name.toUpperCase() === 'GITHUB_ENV') continue;
    if (process.env[name] === value) continue;

    if (PATH_LIKE_VARIABLES.has(name.toUpperCase())) {
      value = deduplicatePathEntries(value);
    }

    const delimiter = `ghadelimiter_${randomUUID()}`;
    if (name.includes(delimiter) || value.includes(delimiter)) {
      throw new Error(`Could not safely export environment variable ${name}`);
    }
    appendFileSync(githubEnv, `${name}<<${delimiter}\n${value}\n${delimiter}\n`, 'utf8');
    exported.push(name);
  }

  const exportedNames = new Set(exported.map((name) => name.toUpperCase()));
  if (!exportedNames.has('PATH') || !exportedNames.has('INCLUDE') || !exportedNames.has('LIB')) {
    throw new Error('vcvarsall.bat did not produce the expected MSVC environment');
  }

  console.log(`MSVC ${arch} developer environment loaded from ${installationPath}`);
  console.log(`Exported ${exported.length} variables: ${exported.join(', ')}`);
}

try {
  main();
} catch (error) {
  console.error(`::error::${error instanceof Error ? error.message : String(error)}`);
  process.exitCode = 1;
}
