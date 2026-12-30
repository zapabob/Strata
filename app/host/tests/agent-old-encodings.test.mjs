// Text files in UTF-16 or in the old Windows code page were a dead end: read said "binary file" or "invalid UTF-8 text", edit and write said "read the
// file, then retry", and nothing named a way. Now the refusal names two commands (plugins/strata-shell.mjs). They are run here as they are printed.
import './helpers/isolate-profile.mjs';
import test from 'node:test';
import assert from 'node:assert/strict';
import { ansi, ansiBytes, windowsPowerShell } from './helpers/windows-ansi.mjs';
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { startScriptedWorker } from './helpers/scripted-worker.mjs';
import { createAgentBridge } from '../server/agent/agent-bridge.mjs';
import { createAgentTools } from '../server/agent/tools-settings.mjs';
import { HARNESS_LINE_ENDS_PATCH } from '../../desktop/scripts/harness-line-ends.mjs';
import { apply, oldEncoding, wayToOldFile } from '../server/agent/plugins/strata-shell.mjs';
import { Patched, shell } from './helpers/shell-patch.mjs';

const windows = { skip: process.platform !== 'win32' && 'files of old Windows programs' };
const ANSI = ansiBytes(ansi.first + '\r\nzweite Zeile\r\n'), WIDE = Buffer.from('\ufeffGr\u00fc\u00dfe\r\nzweite Zeile\r\n', 'utf16le');
function folder(t) {
  const ws = join(mkdtempSync(join(tmpdir(), 'old-files-')), "it's [1]"); mkdirSync(ws); t.after(() => rmSync(join(ws, '..'), { recursive: true, force: true, maxRetries: 5 }));
  return { ws, put: (name, bytes) => { writeFileSync(join(ws, name), bytes); return join(ws, name); } };
}

test('which files are old text: UTF-8, plain ASCII and binary files are not', t => {
  const { put, ws } = folder(t);
  assert.equal(oldEncoding(put('a.txt', ANSI)), 'Default'); assert.equal(oldEncoding(put('w.txt', WIDE)), 'Unicode'); assert.equal(oldEncoding(put('b.txt', Buffer.from(WIDE).swap16())), 'BigEndianUnicode');
  for (const [name, bytes] of [['u.txt', 'Gr\u00fc\u00dfe'], ['p.txt', 'plain'], ['empty', ''], ['x.png', Buffer.from([0x89, 0x50, 0x4e, 0x47, 13, 10, 26, 10, 0, 0xfc])], ['y.bin', Buffer.from([0xfc, 1, 0x61])]]) assert.equal(oldEncoding(put(name, bytes)), null, name);
  assert.equal(oldEncoding(join(ws, 'gone')), null); assert.equal(oldEncoding(put('big.txt', Buffer.alloc(16e6 + 1, 0xfc))), null, 'more than 16 MB are not read for a hint'); assert.equal(oldEncoding(put('most.txt', Buffer.alloc(16e6, 0xfc))), 'Default');
  const cut = Buffer.concat([Buffer.from('K\u00e4ufer \u2713 '), Buffer.from([0xc3]), Buffer.from('x')]); assert.equal(oldEncoding(put('cut.log', cut)), 'UTF8', 'one broken byte makes no old code page');
  assert.equal(oldEncoding(put('tie.log', Buffer.concat([Buffer.from('ok \u2713 '), Buffer.from([0xe2, 0x9c])]))), 'UTF8', 'one good letter and one that was cut'); assert.equal(oldEncoding(put('quote.txt', Buffer.from('\x84Spa\xdf\x93', 'latin1'))), 'Default', 'sharp s and end quote are one valid pair by chance');
  assert.match(wayToOldFile(`cannot read "${join(ws, 'cut.log')}": invalid UTF-8 text`), /^This file is UTF-8 with broken letters in it [\s\S]*Read: Get-Content -LiteralPath '.*cut\.log' -Encoding UTF8\n/);
  assert.equal(wayToOldFile('Error: the folder is blocked: ' + join(ws, 'a.txt')), '', 'a refusal of the gate tells nothing about the file');
  assert.match(wayToOldFile(`cannot read "${join(ws, 'a.txt')}": invalid UTF-8 text`, false), /^Read: .* -Encoding ansi\nChange: .* -Raw -Encoding ansi; Set-Content .* -Encoding ansi -NoNewline$/m, 'PowerShell 7 calls UTF-8 Default');
});

test('the two commands work as printed and every other byte stays', windows, t => {
  const { put } = folder(t);
  for (const [name, bytes, first, coding] of [['a.txt', ANSI, ansi.first, 'ascii'], ['w.txt', WIDE, 'Gr\u00fc\u00dfe', 'utf16le']]) {
    const file = put(name, bytes), way = wayToOldFile(`Error: cannot modify "${file}": file has not been read \u2014 read the file, then retry`);
    assert.equal(windowsPowerShell(/^Read: (.+)$/m.exec(way)[1]), first + '\r\nzweite Zeile\r\n');
    assert.deepEqual(readFileSync(file), bytes);
    assert.equal(windowsPowerShell(/^Change: (.+)$/m.exec(way)[1].replace("'old', 'new'", "'zweite', 'dritte'")), '');
    const needle = Buffer.from('zweite', coding), at = bytes.indexOf(needle);
    assert.notEqual(at, -1);
    assert.deepEqual(readFileSync(file), Buffer.concat([bytes.subarray(0, at), Buffer.from('dritte', coding), bytes.subarray(at + needle.length)]));
  }
});
test('a new letter that the old code page lacks is not lost by the command that the refusal names', windows, t => {
  const s = shell(t, Patched), file = join(s.top, 'a.txt'), change = word => s.run(/^Change: (.+)$/m.exec(wayToOldFile(`cannot read "${file}": invalid UTF-8 text`))[1].replace("'old', 'new'", `'zweite', '${word}'`));
  const word = ansi.second + 'ndere ';
  writeFileSync(file, ANSI);
  assert.deepEqual(change(word + 'zweite'), { code: 0, out: '', err: '' });
  assert.deepEqual(readFileSync(file), ansiBytes(ansi.first + '\r\n' + word + 'zweite Zeile\r\n'), 'the file stays in its code page');
  assert.deepEqual(change(ansi.missing), { code: 0, err: '', out: `[a.txt: the old Windows code page of this file has no '${ansi.missing}'. It is UTF-8 now.]` });
  assert.deepEqual(readFileSync(file), Buffer.from(ansi.first + '\r\n' + word + ansi.missing + ' Zeile\r\n', 'utf8'));
});

test('only a refusal of the file tools gets the line, and only where the shell is', async t => {
  const { put } = folder(t), file = put('a.txt', ANSI), on = {}; let shell = true;
  apply({ shell: { pwshPath: 'C:\\x\\powershell.exe' }, tools: { get: () => (shell ? {} : undefined) }, on: (name, f) => { on[name] = f; } });
  const said = async (name, text, more = {}) => { const { isError = true, ...exec } = more, r = { isError, content: [{ type: 'text', text }] }; return (await on['tools/post-execute']({ name, ...exec }, r, async () => ({ kind: 'accept' }))).content?.[1]?.text ?? ''; };
  const no = `Error: cannot read "${file}": invalid UTF-8 text`;
  assert.match(await said('read', no), /old Windows code page[\s\S]*-Encoding Default/); assert.match(await said('write', `Error: cannot overwrite existing "${file}" without reading it first`), /-Encoding Default/);
  for (const [name, text, more] of [['read', no, { isError: false }], ['read_batch', JSON.stringify([{ range: 1, ok: false, text: no }]), { isError: false }], ['grep', no], ['read', 'Error: cannot read "C:\\gone.txt": binary file']]) assert.equal(await said(name, text, more), '');
  shell = false; assert.equal(await said('read', no), '');
});

test('in a real chat: read, read_batch and edit name the way', { skip: windows.skip || !process.env.STRATA_HARNESS_DIR && 'STRATA_HARNESS_DIR is not set', timeout: 100_000 }, async t => {
  const { ws, put } = folder(t), dir = mkdtempSync(join(tmpdir(), 'old-files-host-')), worker = await startScriptedWorker({ chunkDelayMs: 1, echoChars: 4000 });
  let saved = {}; const settings = createAgentTools({ read: () => saved, write: v => { saved = v; }, dataDir: dir });
  const bridge = createAgentBridge({ dataDir: dir, localInstances: () => [{ id: 'i', label: 'S', baseUrl: worker.url, modelId: 'scripted-model', context: 32768, slots: 2 }], connections: () => [], env: process.env, startTimeoutMs: 90_000, tools: () => settings.profileView() });
  t.after(async () => { await bridge.close(); await worker.close(); rmSync(dir, { recursive: true, force: true, maxRetries: 5 }); });
  put('a.txt', ANSI); put('w.txt', WIDE);
  const call = async (name, args) => {
    const from = worker.requests.length, frames = [];
    await bridge.runTurn({ chatId: 'c', message: `SCRIPT:call ${name} ${JSON.stringify(args)}`, workspacePath: ws, mode: 'bypass', onFrame: f => frames.push(f) });
    assert.equal(frames.at(-1)?.type, 'done', JSON.stringify(frames.at(-1)));
    const { content } = worker.requests.slice(from).map(q => JSON.parse(q.raw)).filter(q => q.messages.at(-1).role === 'tool').at(-1).messages.at(-1);
    return typeof content === 'string' ? content : content.map(p => p.text).join('');
  };
  assert.match(await call('read', { file_path: 'w.txt' }), /binary file\s+This file is text in UTF-16\.[\s\S]*Read: Get-Content -LiteralPath '[^\n]+w\.txt' -Encoding Unicode\nChange: /);
  const edit = await call('edit', { file_path: 'a.txt', old_string: 'zweite', new_string: 'dritte' });
  const red = await call('pwsh', { description: 'Look', command: "'Edition=' + $PSVersionTable.PSEdition; (Get-Location).ProviderPath; Get-Item nope.txt" });
  assert.ok(red.includes("it's [1]"), 'the command runs in the real folder'); assert.doesNotMatch(red, /ErrorAction Stop/, 'an error quotes the command of the model, not ours');
  // The real Harness prefers PowerShell 7 when installed. Its Default means UTF-8.
  const edition = /Edition=(Desktop|Core)\b/.exec(red)?.[1];
  assert.ok(edition, 'the running shell reports its edition');
  const coding = edition === 'Desktop' ? 'Default' : 'ansi';
  assert.match(edit, /invalid UTF-8 text\s+This file is text in the old Windows code page\./);
  assert.ok(edit.includes('-Encoding ' + coding));
  const both = await call('read_batch', { ranges: [{ file_path: 'a.txt' }, { file_path: 'w.txt' }] });
  assert.match(both, new RegExp('-Encoding ' + coding + '[\\s\\S]*-Encoding Unicode'));
  assert.equal(both.match(/This file is/g).length, 2, 'once for each file');
  assert.deepEqual(readFileSync(join(ws, 'a.txt')), ANSI, 'the rejected edit left the original bytes alone');
  assert.deepEqual(readFileSync(join(ws, 'w.txt')), WIDE);
  const way = wayToOldFile('cannot read "' + join(ws, 'a.txt') + '": invalid UTF-8 text', edition === 'Desktop');
  const shown = await call('pwsh', { description: 'Read the legacy file', command: /^Read: (.+)$/m.exec(way)[1] });
  assert.ok(shown.includes(ansi.first), 'the suggested command reads the original text');
  await call('pwsh', { description: 'Change one word', command: /^Change: (.+)$/m.exec(way)[1].replace("'old', 'new'", "'zweite', 'dritte'") });
  assert.deepEqual(readFileSync(join(ws, 'a.txt')), ansiBytes(ansi.first + '\r\ndritte Zeile\r\n'));
  const files = readFileSync(join(process.env.STRATA_HARNESS_DIR, HARNESS_LINE_ENDS_PATCH.file), 'utf8').includes(HARNESS_LINE_ENDS_PATCH.id);
  await t.test('a new script of PowerShell gets a mark that no tool shows, and runs right', { skip: !files && 'the staged Harness lacks ' + HARNESS_LINE_ENDS_PATCH.id }, async () => {
    const text = "$word = '\u00c4rger \u2713'\n$word | Set-Content -LiteralPath word.txt\n$word.Length\n"; await call('write', { file_path: 'say.ps1', content: text });
    assert.equal(readFileSync(join(ws, 'say.ps1'), 'utf8'), '\ufeff' + text);
    for (const [name, args, line] of [['read', { file_path: 'say.ps1' }, /\$word = '\u00c4rger/], ['grep', { pattern: '^.word = ', output_mode: 'content' }, /say\.ps1[\s\S]*\$word = '\u00c4rger/]]) { const seen = await call(name, args); assert.match(seen, line, name); assert.ok(!seen.includes('\ufeff'), name + ' shows no mark'); }
    await call('edit', { file_path: 'say.ps1', old_string: "$word = '\u00c4rger", new_string: "$word = '\u00c4pfel" }); assert.match(await call('pwsh', { description: 'Run', command: './say.ps1' }), /^7\b/m);
    assert.equal(readFileSync(join(ws, 'word.txt'), 'utf8'), '\u00c4pfel \u2713\r\n'); assert.equal(readFileSync(join(ws, 'say.ps1'), 'utf8'), '\ufeff' + text.replace('rger', 'pfel'));
  });
});
