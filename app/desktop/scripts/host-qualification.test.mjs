import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { assertNoControlBytecode, reportedExistingHost } from './host-qualification.mjs';

test('both attach paths identify the exact listener', () => {
  const prefix = '[strata] A Strata host already answers on port 5432';
  const busy = { stdout: 'startup\r\n' + prefix + '.\r\n', stderr: '' };
  const bound = { stdout: '', stderr: prefix + ': not starting a second one, the app attaches to it.\n' };
  for (const log of [busy, bound]) {
    assert.equal(reportedExistingHost(log, 5432), true);
    assert.equal(reportedExistingHost(log, 543), false);
  }
  assert.equal(reportedExistingHost({stdout: '', stderr: 'Port 5432 already in use'}, 5432), false);
});

test('Control stays free of bytecode and empty Python cache directories', t => {
  const control = mkdtempSync(join(tmpdir(), 'strata-control-cache-'));
  t.after(() => rmSync(control, { recursive: true, force: true }));
  const lib = join(control, 'python', 'Lib');
  mkdirSync(lib, { recursive: true });
  writeFileSync(join(lib, 'example.py'), '');
  assertNoControlBytecode(control);
  const cache = join(lib, '__pycache__');
  mkdirSync(cache);
  assert.throws(() => assertNoControlBytecode(control), /Unexpected Python cache/);
  rmSync(cache, { recursive: true });
  writeFileSync(join(lib, 'example.pyc'), '');
  assert.throws(() => assertNoControlBytecode(control), /Unexpected Python cache/);
});
