/** Windows PowerShell 5.1 uses the Windows ANSI code page, independent of the console and Node's locale. */
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { POWERSHELL } from './shell-patch.mjs';

export function windowsPowerShell(command) {
  const run = spawnSync(POWERSHELL, ['-NoProfile', '-NonInteractive', '-Command',
    '[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false);' + command],
    { encoding: 'utf8', windowsHide: true, timeout: 60000 });
  assert.ifError(run.error);
  assert.equal(run.status, 0, run.stderr);
  assert.equal(run.stderr, '');
  return run.stdout;
}

// Keep the original Western vectors on other hosts. Do not change the system code page to run a test.
const page = process.platform === 'win32' ? Number(windowsPowerShell('[Text.Encoding]::Default.CodePage').trim()) : null;
if (process.platform === 'win32') assert.ok(Number.isInteger(page) && page > 0, 'Windows ANSI code page');
const japanese = page === 932;
// The last two bytes of each quoted example happen to form one UTF-8 sequence (DF 93 or DF B0).
// The arrow is representable on CP932. A snowman is not, so it tests the same loss condition there.
export const ansi = Object.freeze(japanese ? {
  first: '\u65e5\u672c\u8a9e 5', letter: '\u3042', second: '\u3044', extra: '\u3046',
  quoted: '\uff71Spa\uff9f\uff70', rewritten: '\u65e5\u672c\u8a9e', missing: '\u2603',
} : {
  first: 'M\u00fcller zahlt 5', letter: '\u00fc', second: '\u00e4', extra: '\u00e9',
  quoted: '\u201eSpa\u00df\u201c', rewritten: 'Stra\u00dfe', missing: '\u2192',
});

// Independent reference bytes for the characters in the fixtures. A typo must not become '?'.
const bytes = japanese
  ? { '\u65e5': '93fa', '\u672c': '967b', '\u8a9e': '8cea', '\u3042': '82a0', '\u3044': '82a2',
      '\u3046': '82a4', '\uff71': 'b1', '\uff9f': 'df', '\uff70': 'b0' }
  : { '\u00fc': 'fc', '\u00e4': 'e4', '\u00e9': 'e9', '\u00df': 'df', '\u201e': '84', '\u201c': '93' };
export function ansiBytes(text) {
  return Buffer.concat(Array.from(text, ch => {
    if (ch.charCodeAt(0) < 128) return Buffer.from(ch, 'ascii');
    assert.ok(bytes[ch], 'Missing ANSI fixture for ' + ch);
    return Buffer.from(bytes[ch], 'hex');
  }));
}

// Best-fit substitutions in an already-written line are chosen by Windows. Ask it outside the patched executor.
export function fallbackBytes(ch) {
  const cp = ch.codePointAt(0);
  assert.ok(cp < 0x10000);
  const out = windowsPowerShell('[Convert]::ToBase64String([Text.Encoding]::Default.GetBytes([char]' + cp + '))');
  const raw = Buffer.from(out.trim(), 'base64');
  assert.ok(raw.length > 0);
  return raw;
}
