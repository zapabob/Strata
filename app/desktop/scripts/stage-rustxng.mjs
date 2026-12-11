#!/usr/bin/env node
/** Pin a locally built GitLab release and ship their notices plus the exact corresponding source. */
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, writeFileSync, renameSync } from 'node:fs';
import { resolve, join } from 'node:path';
import { RUSTXNG_VERSION, RUSTXNG_SHA256 } from '../../host/server/rustxng-runtime.mjs';

const commit = '86d190c3d956c2b5ab81e5633f5ef0bb1716af40';
const root = resolve(import.meta.dirname, '../../..');
const destination = join(root, 'app/desktop/src-tauri/resources/harness/rustxng');
const mirror = 'https://gitlab.com/sahenjp/rustxng-mirror';
const release = mirror + '/-/raw/v' + RUSTXNG_VERSION + '/';
const inputs = [
  { name: 'rustxng.exe', url: mirror + '/-/tree/v' + RUSTXNG_VERSION, sha256: RUSTXNG_SHA256 },
  { name: 'LICENSE', url: release + 'LICENSE', sha256: '57c8ff33c9c0cfc3ef00e650a1cc910d7ee479a8bc509f6c9209a7c2a11399d6' },
  { name: 'NOTICE', url: release + 'NOTICE', sha256: 'bbf005170c1afbb378a2838780621032df4d2b25b3b1b9ae91115142958ad09b' },
  { name: 'corresponding-source.tar.gz', url: mirror + '/-/archive/v' + RUSTXNG_VERSION + '/rustxng-mirror-v' + RUSTXNG_VERSION + '.tar.gz', sha256: '62e6e6bff1cb1ef731b2483e5bb801a8cea281bcfb9c181b3b4f1f515d204de4' },
];
const sha = bytes => createHash('sha256').update(bytes).digest('hex');
if (!process.argv.includes('--execute')) {
  console.log(JSON.stringify({ execute: false, destination, profile: 'full', commit, inputs }, null, 2));
} else {
  mkdirSync(destination, { recursive: true });
  const dir = process.env.STRATA_RUSTXNG_SOURCE;
  if (!dir) throw new Error('Set STRATA_RUSTXNG_SOURCE to the GitLab mirror checkout');
  const git = (...args) => execFileSync('git', ['-C',dir,...args], {encoding:'utf8'}).trim();
  if (git('rev-parse','HEAD') !== commit || git('status','--porcelain')) throw new Error('RustXNG source must match the pinned commit');
  if (process.argv.includes('--build')) execFileSync('cargo',['build','--release','--locked','--bin','rustxng','-j','5'],{cwd:dir,stdio:'inherit'});
  const files = {};
  const verified = [];
  for (const input of inputs) {
    const path = join(destination, input.name);
    let bytes;
    if (input.name === 'rustxng.exe') bytes = readFileSync(join(dir,'target/release/rustxng.exe'));
    else if (existsSync(path)) bytes = readFileSync(path);
    else {
      const response = await fetch(input.url, { signal: AbortSignal.timeout(120_000) });
      if (!response.ok) throw new Error(`Download failed for ${input.name}: ${response.status}`);
      bytes = Buffer.from(await response.arrayBuffer());
      if (bytes.length > 64 * 1024 * 1024 || bytes.length < 100) throw new Error('Unexpected RustXNG download size.');
    }
    const digest = sha(bytes);
    if (input.sha256 && input.sha256 !== digest) throw new Error(`RustXNG checksum mismatch: ${input.name}`);
    verified.push([path,bytes]);
    files[input.name] = { url: input.url, sha256: digest, bytes: bytes.length };
  }
  const record = { version: RUSTXNG_VERSION, profile: 'full', sourceCommit: commit, license: 'AGPL-3.0-or-later', unmodifiedOfficialBinary: false, builtFromGitLabMirror: mirror, files };
  const manifest = join(destination, 'SOURCE.json');
  for(const [path,bytes] of verified) {
    if(existsSync(path) && sha(readFileSync(path))===sha(bytes)) continue;
    const tmp=path+'.stage-'+process.pid;
    writeFileSync(tmp,bytes,{flag:'wx'});
    renameSync(tmp,path);
  }
  writeFileSync(manifest, JSON.stringify(record, null, 2) + '\n');
  console.log(JSON.stringify(record, null, 2));
}
