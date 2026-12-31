import { execFileSync } from 'node:child_process';
import { createHash, randomBytes } from 'node:crypto';
import { join, resolve } from 'node:path';

const prefix = 'STRATA_CLOUD_';
const managed = /^STRATA_CLOUD_[A-F0-9]{32}_[A-F0-9]{24}_API_KEY$/;
const windows = process.platform === 'win32';

// User environment variables are inherited at logon. Do not propagate the entire
// provider list to tools. The Host reads individual values from the user scope.
if (windows) for (const name of Object.keys(process.env)) {
  if (managed.test(name.toUpperCase())) delete process.env[name];
}

// No key material in argv, shell source, diagnostics or a temporary script.
const script = `
$ErrorActionPreference='Stop'
[Console]::InputEncoding=[Text.Encoding]::UTF8
[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)
$r=ConvertFrom-Json -InputObject ([Console]::In.ReadToEnd())
if ($r.op -eq 'create') {
  if ($null -ne [Environment]::GetEnvironmentVariable($r.name,'User')) { throw 'occupied' }
  [Environment]::SetEnvironmentVariable($r.name,$r.value,'User')
} elseif ($r.op -eq 'remove') {
  [Environment]::SetEnvironmentVariable($r.name,$null,'User')
}
[Console]::Write([Environment]::GetEnvironmentVariable($r.name,'User'))
`;

export function userEnvironment(op, name, value) {
  if (!managed.test(name)) throw new Error('Invalid provider environment reference.');
  try {
    return execFileSync(join(process.env.SystemRoot || 'C:\Windows', 'System32', 'WindowsPowerShell', 'v1.0', 'powershell.exe'),
      ['-NoLogo', '-NoProfile', '-NonInteractive', '-Command', script], {
        windowsHide: true, timeout: 15000, encoding: 'utf8', maxBuffer: 65536,
        input: JSON.stringify({ op, name, value }), stdio: ['pipe','pipe','ignore'],
      });
  } catch { throw new Error('Could not access the Windows user environment for this API key.'); }
}

// Host tests must never edit the desktop user's environment.
const sandbox = new Map();
function isolated(op, name, value) {
  if (op === 'create') sandbox.set(name, value);
  if (op === 'remove') sandbox.delete(name);
  return sandbox.get(name) ?? '';
}
export const defaultProviderEnvironment = windows ? (process.env.NODE_TEST_CONTEXT ? isolated : userEnvironment) : null;

export function environmentRows(storage, directory, env) {
  if (!env) return storage;
  const cache = new WeakMap();
  const binding = row => prefix + createHash('sha256')
    .update(JSON.stringify([resolve(directory).toLowerCase(), row.id, row.baseUrl, row.protocol]))
    .digest('hex').slice(0, 32).toUpperCase() + '_';
  const owns = row => typeof row.apiKeyEnv === 'string' && managed.test(row.apiKeyEnv) && row.apiKeyEnv.startsWith(binding(row));
  function hydrate(row) {
    if (!row.apiKeyEnv || row.apiKey) return row;
    if (!owns(row)) return { ...row, apiKey: '' };
    if (!cache.has(row)) {
      let key;
      try { key = env('read', row.apiKeyEnv); }
      catch { console.warn('[strata] Windows provider key unavailable. Reopen Strata to retry.'); }
      cache.set(row, { ...row, apiKey: typeof key === 'string' && !/[\r\n\0]/.test(key) ? key : '' });
    }
    return cache.get(row);
  }
  function remove(name) {
    try { if (env('remove', name)) throw new Error(); }
    catch { console.warn('[strata] A retired provider variable could not be removed:', name); }
  }
  function set(next) {
    const before = storage.get(), created = [];
    const retired = new Set(before.filter(owns).map(row => row.apiKeyEnv));
    try {
      const safe = next.map(row => {
        const { apiKey, apiKeyEnv, ...metadata } = row;
        const old = before.find(item => item.id === row.id);
        if (old && owns(old) && binding(old) === binding(row) &&
            (apiKeyEnv === old.apiKeyEnv || (apiKey && hydrate(old).apiKey === apiKey))) {
          retired.delete(old.apiKeyEnv);
          return { ...metadata, apiKeyEnv: old.apiKeyEnv };
        }
        if (!apiKey) return metadata;
        if (typeof apiKey !== 'string' || /[\r\n\0]/.test(apiKey)) throw new Error('Invalid API key.');
        const name = binding(row) + randomBytes(12).toString('hex').toUpperCase() + '_API_KEY';
        const result = env('create', name, apiKey);
        created.push(name);
        if (result !== apiKey) throw new Error('Windows did not retain the complete key.');
        const saved = { ...metadata, apiKeyEnv: name };
        cache.set(saved, { ...saved, apiKey });
        return saved;
      });
      storage.set(safe);
    } catch (error) {
      created.forEach(remove);
      throw error;
    }
    retired.forEach(remove);
  }
  function migrate() {
    const rows = storage.known();
    if (!rows.some(row => Object.hasOwn(row, 'apiKey'))) return;
    try { set(rows); }
    catch { console.warn('[strata] Provider migration failed. The original connection file was retained.'); }
  }
  migrate();
  return { get: () => storage.get().map(hydrate), known: () => storage.known().map(hydrate), set, migrate };
}
