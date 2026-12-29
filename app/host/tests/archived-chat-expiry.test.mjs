import './helpers/isolate-profile.mjs';
import { createChatStore } from '../server/chat-store.mjs';
import { installFakeHostFetch } from './helpers/fake-host-chats.mjs';
import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { pathToFileURL } from 'node:url';
import { build } from 'esbuild';

const root = join(import.meta.dirname, '..');
const built = await build({
  stdin: {
    contents: `export { splitExpiredArchivedSessions, stampLegacyArchivedSessions, pruneExpiredArchivedSessions, ARCHIVED_CHAT_RETENTION_MS, archivedChatRetentionEnabled, setArchivedChatRetentionEnabled, expiredTrash, pruneExpiredTrash, toggleArchive, newSession, getState, TRASH_RETENTION_MS, loadChatsFromHost, flushSessions } from './src/lib/store';`,
    resolveDir: root, loader: 'ts',
  },
  bundle: true, write: false, format: 'esm', platform: 'node', jsx: 'automatic', logLevel: 'silent',
  loader: { '.json': 'json', '.tsx': 'tsx', '.css': 'empty', '.woff2': 'empty', '.woff': 'empty', '.ttf': 'empty' },
  banner: { js: "import { createRequire } from 'node:module'; const require = createRequire(import.meta.url);" },
});
const tmp = mkdtempSync(join(tmpdir(), 'strata-archive-expiry-'));
writeFileSync(join(tmp, 'mod.mjs'), built.outputFiles[0].text);
const { splitExpiredArchivedSessions, stampLegacyArchivedSessions, pruneExpiredArchivedSessions, ARCHIVED_CHAT_RETENTION_MS, archivedChatRetentionEnabled, setArchivedChatRetentionEnabled, expiredTrash, pruneExpiredTrash, toggleArchive, newSession, getState, TRASH_RETENTION_MS, loadChatsFromHost, flushSessions } =
  await import(pathToFileURL(join(tmp, 'mod.mjs')).href);
rmSync(tmp, { recursive: true, force: true });

const DAY = 24 * 60 * 60 * 1000;
const NOW = Date.parse('2026-12-10T12:00:00Z');
const base = { title: 't', createdAt: '2026-10-01T00:00:00Z', updatedAt: '2026-10-02T00:00:00Z', messages: [], workspace: 'w', tokensIn: 0, tokensOut: 0 };

test('old, undated and malformed archives remain permanent after an offline year', () => {
  const sessions = [undefined, 'bad', base.createdAt].map((archivedAt,i) => ({...base,id:String(i),archived:true,archivedAt}));
  assert.deepEqual(expiredTrash(sessions, NOW + 365 * DAY, new Set()), []);
  assert.equal(sessions[0].archivedAt, undefined);
});

test('only an explicit move to Trash can expire, exactly at the seven-day boundary', () => {
  assert.equal(TRASH_RETENTION_MS, 7*DAY);
  const old = {...base,id:'a',archived:true,archivedAt:base.createdAt,trashedAt:new Date(NOW).toISOString()};
  const restored = {...old,id:'b',trashedAt:undefined};
  const rows = [old,restored,{...old,id:'c',trashedAt:'broken'}, {...old,id:'d'}];
  assert.deepEqual(expiredTrash(rows, NOW + 7*DAY-1, new Set()), []);
  assert.deepEqual(expiredTrash(rows, NOW + 7*DAY, new Set(['d'])), [old]);
});

test('archiving and restoring do not create a deadline or erase an offline conversation', () => {
  const s = newSession();
  toggleArchive(s.id,base.createdAt);
  const saved = () => getState().sessions.find(row=>row.id === s.id);
  assert.equal(saved().archived,true);
  assert.equal(saved().trashedAt,undefined);
  pruneExpiredTrash(NOW);
  assert.equal(saved().archivedAt,base.createdAt);
  toggleArchive(s.id);
  assert.equal(saved().archived,false);
  assert.equal(saved().archivedAt,undefined);
});

test('archives are kept until retention is explicitly enabled', () => {
  const values = new Map();
  globalThis.localStorage = { getItem: key => values.get(key) ?? null, setItem: (key, value) => values.set(key, value), removeItem: key => values.delete(key) };
  const chat = newSession();
  toggleArchive(chat.id, new Date(NOW - 100 * DAY).toISOString());
  assert.equal(archivedChatRetentionEnabled(), false);
  assert.equal(pruneExpiredArchivedSessions(NOW), 0);
  assert.ok(getState().sessions.find(s => s.id === chat.id));
  setArchivedChatRetentionEnabled(true, NOW);
  assert.equal(archivedChatRetentionEnabled(), true);
  assert.equal(getState().sessions.find(s => s.id === chat.id).archivedAt, new Date(NOW).toISOString());
  assert.equal(pruneExpiredArchivedSessions(NOW + 6 * DAY), 0);
  setArchivedChatRetentionEnabled(false, NOW);
  assert.equal(pruneExpiredArchivedSessions(NOW + 100 * DAY), 0);
  toggleArchive(chat.id);
  setArchivedChatRetentionEnabled(true, NOW);
});

test('a legacy chat survives the first load and the next hourly pass, is stamped, and expires seven days after the stamp', async t => {
  const dir = mkdtempSync(join(tmpdir(), 'strata-legacy-archive-'));
  const disk = createChatStore({ dir });
  const transport = installFakeHostFetch(disk);
  t.after(async () => { await flushSessions(); transport.restore(); await disk.close?.(); rmSync(dir, { recursive: true, force: true, maxRetries: 3 }); });
  const values = new Map();
  globalThis.localStorage = { get length() { return values.size; }, key: i => [...values.keys()][i] ?? null, getItem: key => values.get(key) ?? null, setItem: (key, value) => values.set(key, value), removeItem: key => values.delete(key) };
  setArchivedChatRetentionEnabled(false, NOW - 9 * DAY);
  setArchivedChatRetentionEnabled(true, NOW - 8 * DAY);
  assert.equal(archivedChatRetentionEnabled(), true);
  await loadChatsFromHost();
  assert.equal(getState().historyOffline, false);
  const chat = newSession();
  const id = chat.id;
  // archived by 0.2.23: archived true, no archivedAt, last updated long ago
  toggleArchive(id, '2026-10-02T00:00:00.000Z');
  const mine = () => getState().sessions.find(s => s.id === id);
  assert.ok(mine(), 'the chat exists');
  Object.assign(mine(), { archived: true, updatedAt: '2026-10-02T00:00:00.000Z', createdAt: '2026-10-01T00:00:00.000Z' });
  delete mine().archivedAt;
  assert.equal(mine().archivedAt, undefined);
  assert.equal(pruneExpiredArchivedSessions(NOW - 2 * DAY), 0, 'the first week after opting in is protected');
  assert.equal(mine().archivedAt, undefined);

  assert.equal(pruneExpiredArchivedSessions(NOW), 0, 'first load: nothing is deleted');
  assert.ok(mine(), 'the legacy chat is still there');
  assert.equal(mine().archivedAt, new Date(NOW).toISOString(), 'and it is stamped with now');

  assert.deepEqual((await flushSessions()).failed, []);
  assert.equal(pruneExpiredArchivedSessions(NOW + 60 * 60 * 1000), 0, 'the next hourly pass keeps it');
  assert.ok(mine());
  assert.equal(pruneExpiredArchivedSessions(NOW + 7 * DAY - 1000), 0, 'just before seven days it is still kept');
  assert.ok(mine());
  assert.equal(pruneExpiredArchivedSessions(NOW + 7 * DAY), 1, 'seven days after the stamp it expires');
  assert.equal(mine(), undefined, 'and is deleted');
  assert.deepEqual((await flushSessions()).failed, []);
  assert.equal(await disk.read(id), null, 'the expired chat was removed from the host too');
});

test('only a connected window with a completed read can sweep trash', () => {
  const src = readFileSync(join(root, 'src/lib/store.ts'),'utf8');
  assert.match(src,/trashSweep = setInterval/);
  assert.match(src,/if \(!chatsRead \|\| state.historyOffline\) return;/);
  assert.match(src,/if \(!archiveRetentionEnabled \|\| !chatsRead \|\| state\.historyOffline\) return 0;/);
  assert.match(src,/if \(!chatsRead \|\| state\.historyOffline\) return;\s+pruneExpiredArchivedSessions\(now\);/);
  assert.match(src,/if \(chatsRead\) pruneExpiredTrash\(\)/);
});
