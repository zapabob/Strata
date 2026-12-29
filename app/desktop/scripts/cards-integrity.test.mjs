import assert from 'node:assert/strict';
import {copyFileSync, mkdtempSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import test from 'node:test';

import {CARD_NOTICES, verifyCardNotices, verifyWindowsCards} from './cards-integrity.mjs';

function scratch(t) {
  const dir = mkdtempSync(join(tmpdir(), 'hakua-card-gate-'));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  return dir;
}

test('the Windows card gate rejects missing, substituted and extra files', t => {
  const dir = scratch(t);
  const reject = () => assert.throws(() => verifyWindowsCards(dir), /renderer/);
  reject();
  writeFileSync(join(dir, '.gitignore'), '/strata-cards.exe\n');
  reject();
  writeFileSync(join(dir, 'strata-cards.exe'), 'MZ');
  reject();
  writeFileSync(join(dir, 'unlisted.dll'), 'MZ');
  reject();
});

test('card notice pins cover both sources and the distribution manifest', t => {
  const dir = scratch(t);
  const record = {files: {}};
  for (const [name, digest] of Object.entries(CARD_NOTICES)) {
    copyFileSync(resolve(import.meta.dirname, '../../cards/licenses', name), join(dir, name));
    record.files['cards/' + name] = digest;
  }
  assert.equal(Object.keys(record.files).length, 2);
  verifyCardNotices(dir, record);
  for (const name of Object.keys(CARD_NOTICES)) {
    const incomplete = structuredClone(record);
    delete incomplete.files['cards/' + name];
    assert.throws(() => verifyCardNotices(dir, incomplete), /notice/);
    incomplete.files['cards/' + name] = '0'.repeat(64);
    assert.throws(() => verifyCardNotices(dir, incomplete), /notice/);
  }
  writeFileSync(join(dir, 'model-icons-NOTICE.txt'), 'changed');
  assert.throws(() => verifyCardNotices(dir, record), /notice/);
});
