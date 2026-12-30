import assert from 'node:assert/strict';
import { join } from 'node:path';
import { shell, Shipped } from './shell-patch.mjs';

// The host localizes both the action and the WhatIf prefix. Match the native
// notice in the same test directory, including the action, every path and order.
export function whatIfNotice(t, s, command, ...files) {
  assert.match(command, / -WhatIf$/);
  const native = shell(t, Shipped).run(command, s.top);
  assert.deepEqual([native.code, native.err], [0, '']);
  for (const file of files) assert.ok(native.out.includes(join(s.top, file)), native.out);
  return native.out;
}

// Windows PowerShell 5.1 wraps the message at the console width. Match error
// records one by one, keeping the offending target separate from the source echo.
export function assertShellErrors(err, id, category, exception, source, ...targets) {
  if (!targets.length) targets.push(null);
  const ids = [...err.matchAll(/^[ \t]*\+[ \t]+FullyQualifiedErrorId[ \t]*:[ \t]*(.+)$/gm)];
  assert.deepEqual(ids.map(m => m[1].trim()), targets.map(() => id), err);
  let start = 0;
  const compact = s => s.replace(/\s+/g, '').replaceAll('/', '\\');
  for (const [i, match] of ids.entries()) {
    const block = err.slice(start, match.index).trim();
    start = match.index + match[0].length;
    const at = block.search(/^\+ /m);
    assert.ok(at > 0, block);
    const message = block.slice(0, at);
    const site = block.slice(at).split('\n')[0];
    assert.ok(site.includes(source), block);
    if (targets[i]) assert.ok(compact(message).includes(compact(targets[i])), block);
    const meta = compact(block.slice(at)).split('+CategoryInfo:');
    assert.equal(meta.length, 2, block);
    assert.ok(meta[1].startsWith(category + ':'), block);
    assert.ok(meta[1].includes('[' + id.split(',')[1] + ']'), block);
    assert.equal(meta[1].split(/[,、]/).at(-1), exception, block);
  }
  assert.equal(err.slice(start).trim(), '', err);
}
