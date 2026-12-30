/** Mounted picker interactions. Host load/trust verification remains a separate server contract. */
import './helpers/isolate-profile.mjs';
import test, { after } from 'node:test';
import assert from 'node:assert/strict';
import { build } from 'esbuild';
import { chromium } from 'playwright-core';
import { resolve } from 'node:path';
import { testBrowserExecutable, TEST_BROWSER_LAUNCH_TIMEOUT_MS } from './helpers/browser-executable.mjs';

const root = resolve(import.meta.dirname, '..');
const boundaries = {
  store: `import {useSyncExternalStore} from 'react';
const listeners = new Set();
const subscribe = fn => { listeners.add(fn); return () => listeners.delete(fn); };
const put = patch => { window.__state = { ...window.__state, ...patch }; listeners.forEach(fn => fn()); };
window.__changeRoute = put;
export const getState = () => window.__state;
export const useStore = select => useSyncExternalStore(subscribe, () => select(getState()));
export const useLifecycle = () => ({ allowed: true });
export const selectRemoteModel = value => { window.__selections.push(value); put({ remoteModel: value }); };
export async function loadVariant(id) {
  window.__loads.push(id);
  const { library } = getState();
  put({ library: { ...library, loaded: id, variants: library.variants.map(v => ({ ...v, state: v.id === id ? 'loaded' : 'installed' })) } });
  return true;
}
let serial = 0;
export function pushToast(tone, title, body, action) {
  const id = 'toast-' + ++serial;
  put({ toasts: [...getState().toasts, { id, tone, title, body, action }] });
  return id;
}
export const dismissToast = id => put({ toasts: getState().toasts.filter(t => t.id !== id) });
export const holdToast = () => {}, releaseToast = () => {}, dismissActionError = () => {};
export const openModelHelp = () => {}, go = () => {}, setSettingsSection = () => {};`,
  native: `import {useSyncExternalStore} from 'react';
const listeners = new Set();
export function subscribeNative(fn) { listeners.add(fn); return () => listeners.delete(fn); }
export const nativeState = () => window.__native;
export const useNative = (select = value => value) => useSyncExternalStore(subscribeNative, () => select(nativeState()));
export const isNativeJobBusy = job => job.state === 'running' || job.state === 'cancelling';
const put = patch => { window.__native = { ...nativeState(), ...patch }; listeners.forEach(fn => fn()); };

// The host acknowledges operations before it publishes their progress. Only the
// real useChatChoice watcher can clear the API selection or request a new default.
export async function nativeAction(path, body = {}, onAccepted) {
  window.__actions.push({ path, body });
  if (path === 'operations' && body.kind === 'load') {
    const { model } = body.args;
    const saved = nativeState().installed.models.find(m => m.model === model);
    if (!saved || !saved.ready || window.__finishNative) throw new Error('Unexpected load: ' + model);
    const job = { id: 'load-' + model, kind: 'load', model, state: 'running', startedAt: new Date().toISOString(), summary: 'Loading', error: null, result: null };
    onAccepted?.(job);
    window.__finishNative = ok => {
      delete window.__finishNative;
      const done = { ...job, state: ok ? 'done' : 'error', error: ok ? null : 'Model load failed' };
      const ready = { id: 'instance-' + model, model, label: saved.model_name, status: 'ready', loadedAt: new Date().toISOString(), gpus: [] };
      put({ jobs: nativeState().jobs.map(j => j.id === job.id ? done : j), ...(ok ? { instances: [ready], defaultId: null } : {}) });
    };
    put({ jobs: [...nativeState().jobs, job] });
    return job;
  }
  const ready = nativeState()?.instances.find(i => i.status === 'ready' && path === 'instances/' + i.id + '/default');
  if (!ready) throw new Error('Unexpected native action: ' + path);
  put({ defaultId: ready.id });
}`,
  i18n: 'export const currentLanguage=()=>localeTag();export const localeTag=()=>\'en-US\';export const tr=(value,args)=>typeof value===\'string\'?value.replace(/\\{(\\d+)\\}/g,(_,i)=>args?.[i]??_):value;',
};
const bundle = await build({
  stdin:{contents:`import React from 'react';import {createRoot} from 'react-dom/client';import {ChatModelPicker} from './src/components/ChatModelPicker';import {Toasts} from './src/components/ui';createRoot(document.getElementById('root')).render(<><ChatModelPicker/><Toasts/></>);`,resolveDir:root,loader:'tsx'},
  bundle:true,write:false,outfile:'picker.js',format:'iife',platform:'browser',jsx:'automatic',define:{'process.env.NODE_ENV':'"test"'},
  plugins:[{name:'controlled-picker-boundaries',setup(b){
    b.onResolve({filter:/\/lib\/(store|native|i18n)$|^\.\/(i18n|store|native)$/},a=>({path:a.path.split('/').at(-1),namespace:'boundary'}));
    b.onLoad({filter:/.*/,namespace:'boundary'},a=>({contents:boundaries[a.path],loader:'jsx',resolveDir:root}));
  }}],
});
let browserPromise;
after(async()=>{if(browserPromise)await browserPromise.then(b=>b.close(),()=>{});});
async function fixture(t,{backend='Automatic',loaded=null,native=null,served=backend!=='Automatic'}={}) {
  const env={...process.env};
  if(process.env.STRATA_TEST_WINDOWS_PROFILE){env.USERPROFILE=process.env.STRATA_TEST_WINDOWS_PROFILE;delete env.HOME;}
  browserPromise??=chromium.launch({executablePath:testBrowserExecutable(),headless:true,env,timeout:TEST_BROWSER_LAUNCH_TIMEOUT_MS,args:['--disable-gpu','--disable-background-networking','--disable-component-update','--no-first-run']});
  const context=await (await browserPromise).newContext();t.after(()=>context.close());
  const page=await context.newPage();page.setDefaultTimeout(5000);
  const errors=[];page.on('pageerror',e=>errors.push(e.message));t.after(()=>assert.deepEqual(errors,[]));
  await page.route(/^https?:/,r=>r.abort());
  await page.route('http://127.0.0.1/',r=>r.fulfill({contentType:'text/html',body:'<!doctype html><div id="root"></div>'}));
  await page.route('**/api/native/downloads', r => r.fulfill({ json: { items: [], active: 0, worker: false, hubModels: [] } }));
  await page.route('**/api/benchmarks/muse', r => r.fulfill({ json: [] }));
  await page.goto('http://127.0.0.1/');
  await page.evaluate(({backend,loaded,native,served})=>{
    window.__selections=[];window.__loads=[];
    window.__native=native;window.__actions=[];
    window.__state={activeSession:'chat-one',remoteModel:null,toasts:[],providersLoading:false,streaming:false,hardware:null,
      engine:{beginner:{contextLength:'32K'},expert:[{id:'runtime.backend',value:backend,options:['Automatic','PrismML','TurboQuant','BasinKV']}]},
      providers:{connections:[{id:'remote',name:'Provider',models:[{id:'api',name:'Remote API'}]}]},
      library:{mode:'real',served:served?[{id:'local',servedAt:'2026-01-01T00:00:00Z'}]:[],loaded,current:'local',variants:[{id:'local',name:'Imported model',family:'Imported family',local:{path:'fixture.gguf'},quant:'Q4_K_M',state:loaded?'loaded':'installed',diskGb:1,contextMax:32768,ramClass:{minGb:1,maxGb:2}}]}};
  },{backend,loaded,native,served});
  const css=bundle.outputFiles.find(f=>f.path.endsWith('picker.css'));
  if(css)await page.addStyleTag({content:css.text});
  await page.addScriptTag({content:bundle.outputFiles.find(f=>f.path.endsWith('picker.js')).text});
  return page;
}
const apiTab=p=>p.getByRole('menuitemradio',{name:'API',exact:true}).click();
const localTab=p=>p.getByRole('menuitemradio',{name:'Local server',exact:true}).click();
const open=p=>p.getByRole('button',{name:/^Choose model:/}).click();
const imported=p=>p.getByRole('menuitemradio').filter({has:p.getByText('Imported model',{exact:true})});
test('completed Hub models reopen the local scanner at the first shard', async t => {
  const page = await fixture(t, {});
  const path = 'C:/models/GLM 日本語/M-Q4_K-00001-of-00002.gguf';
  await page.route('**/api/native/downloads', route => route.fulfill({ json: {
    items: [], active: 0, worker: false, hubModels: [{ title: 'org/GLM-5.4 · Q4_K', path }],
  } }));
  await open(page);
  await page.getByRole('menuitem', { name: /org\/GLM-5.4/ }).click();
  await page.waitForURL('**/#/models/local-import?*');
  assert.equal(new URLSearchParams(new URL(page.url()).hash.split('?')[1]).get('path'), path);
});
test('Uncensored in the chat picker opens the ranked Hub and queues the chosen quant', async t => {
  const page = await fixture(t, {});
  const revision = 'a'.repeat(40);
  const repo = 'org/GLM-5.4-Uncensored';
  let selected, query;
  await page.route('**/api/hf-discovery/refresh', route => {
    query = route.request().postDataJSON();
    return route.fulfill({ json: { query, fetchedAt: new Date().toISOString(), models: [{
      name: 'GLM-5.4', repo, revision, family: 'glm54', downloads: 123, choices: [
        { name: 'M-IQ1_M.gguf', quant: 'IQ1_M', count: 1, bytes: 100 },
        { name: 'M-IQ2_XXS-00001-of-00006.gguf', quant: 'IQ2_XXS', count: 6, bytes: 211420782304 },
      ],
    }] } });
  });
  await page.route('**/api/hf-discovery/download', route => {
    selected = route.request().postDataJSON();
    return route.fulfill({ json: { item: { files: [{ to: '/models/' + selected.file }] } } });
  });
  await page.route('**/api/native/downloads', route => route.fulfill({ json: { items: [], active: 0, worker: false } }));
  await open(page);
  await page.getByRole('menuitem', { name: 'Uncensored · HF Hub' }).click();
  await page.getByRole('combobox', { name: repo }).selectOption({ index: 1 });
  assert.equal(query.search, 'Uncensored');
  assert.equal(await page.getByRole('option').last().innerText(), 'IQ2_XXS · 211 GB · 6 files');
  await page.getByRole('button', { name: 'Download', exact: true }).click();
  await page.getByRole('button', { name: 'Queued' }).waitFor();
  assert.deepEqual(selected, { repo, revision, file: 'M-IQ2_XXS-00001-of-00006.gguf' });
});
for(const backend of ['PrismML','TurboQuant']) {
  test(`${backend}: loaded local -> remote API -> same local without reloading`,async t=>{
    const p=await fixture(t,{backend,loaded:'local'});
    await open(p);await apiTab(p);await p.getByRole('menuitemradio',{name:/Remote API/}).click();
    await p.getByRole('button',{name:'Choose model: Remote API'}).waitFor();
    await open(p);await localTab(p);await imported(p).click();
    await p.getByRole('button',{name:'Choose model: Imported model'}).waitFor();
    assert.deepEqual(await p.evaluate(()=>window.__selections),[{connectionId:'remote',modelId:'api'},null]);
    assert.deepEqual(await p.evaluate(()=>window.__loads),[]);
  });
  test(`${backend}: installed import still uses the confirmed load action`,async t=>{
    const p=await fixture(t,{backend});await open(p);
    await imported(p).click();
    await p.getByRole('dialog',{name:'Switch to Imported model?',exact:true}).waitFor();
    assert.equal(await p.getByRole('dialog').getByText('Imported family',{exact:true}).count(),1);assert.deepEqual(await p.evaluate(()=>window.__loads),[]);
    await p.getByRole('button',{name:'Switch version',exact:true}).click();
    await p.getByRole('button',{name:'Choose model: Imported model'}).waitFor();
    assert.deepEqual(await p.evaluate(()=>window.__loads),['local']);
  });
}
test('Automatic does not offer an unloaded generic import',async t=>{
  const p=await fixture(t);await open(p);await localTab(p);
  assert.equal(await imported(p).count(),0);
  await apiTab(p);await p.getByRole('menuitemradio',{name:/Remote API/}).click();await open(p);await localTab(p);
  assert.equal(await imported(p).count(),0);
  assert.deepEqual(await p.evaluate(()=>window.__loads),[]);
});
test('a loaded import remains reachable when the next-load backend setting is Automatic',async t=>{
  const p=await fixture(t,{loaded:'local'});await open(p);
  await apiTab(p);await p.getByRole('menuitemradio',{name:/Remote API/}).click();await open(p);await localTab(p);
  await imported(p).click();
  await p.getByRole('button',{name:'Choose model: Imported model'}).waitFor();
  assert.deepEqual(await p.evaluate(()=>window.__loads),[]);
});

const running = { id: 'another-instance', model: 'another', loadedAt: '2026-01-01T00:00:00Z' };
const nativeFixture = {
  instances: [{ ...running, label: 'Other native', status: 'ready', gpus: [] }],
  defaultId: running.id, jobs: [], installed: { models: [{ model: 'q38', model_name: 'Q38 test', ready: true }] },
  servingPolicies: { q38: { id: 'q38dense' } },
};
const remote = { connectionId: 'remote', modelId: 'api' };
const load = { path: 'operations', body: { kind: 'load', args: {
  model: 'q38', multiple: false, localOnly: true, confirmedUnloads: [running],
} } };
const apiChip = p => p.getByRole('button', { name: 'Choose model: Remote API', exact: true });
async function selectApiFromNative(p) {
  await open(p);
  await apiTab(p);
  // The native layout lists cloud actions. The legacy layout marks the active choice with a radio.
  await p.getByRole('menuitem', { name: /Remote API/ }).click();
  await apiChip(p).waitFor();
  await open(p);
  await localTab(p);
}
async function pendingQ38(t) {
  const p = await fixture(t, { native: nativeFixture });
  await selectApiFromNative(p);
  await p.getByRole('menuitem', { name: /Q38 test/ }).click();
  const chip = p.getByRole('button', { name: 'Choose model: Loading Q38 test…', exact: true });
  await chip.waitFor();
  assert.equal(await chip.getAttribute('data-loading'), 'true');
  assert.deepEqual(await p.evaluate(() => ({
    actions: window.__actions, selections: window.__selections, route: window.__state.remoteModel,
    current: window.__native.defaultId, jobs: window.__native.jobs.map(j => [j.kind, j.model, j.state]),
  })), { actions: [load], selections: [remote], route: remote, current: running.id, jobs: [['load', 'q38', 'running']] });
  return p;
}
test('installed Q38 remains in the picker with another native model loaded and switches only after readiness', async t => {
  const p = await pendingQ38(t);
  await p.evaluate(() => window.__finishNative(true));
  await p.getByRole('button', { name: 'Choose model: Q38 test', exact: true }).waitFor();
  assert.deepEqual(await p.evaluate(() => window.__actions), [load, { path: 'instances/instance-q38/default', body: {} }]);
  assert.deepEqual(await p.evaluate(() => window.__selections), [remote, null]);
  assert.equal(await p.evaluate(() => window.__native.defaultId), 'instance-q38');
  assert.equal(await p.evaluate(() => window.__state.remoteModel), null);
  assert.equal(await p.locator('[aria-live="polite"] [data-tone="success"] .st-toast__title').innerText(), 'Q38 test is ready for chat.');
});
for (const [change, state] of [
  ['chat', { activeSession: 'chat-two' }],
  ['API choice', { remoteModel: { connectionId: 'second', modelId: 'new' } }],
]) test('a pending Q38 load leaves a later ' + change + ' intact', async t => {
  const p = await pendingQ38(t);
  await p.evaluate(next => { window.__changeRoute(next); window.__finishNative(true); }, state);
  assert.deepEqual(await p.evaluate(() => window.__selections), [remote]);
  assert.deepEqual(await p.evaluate(() => window.__state.remoteModel), state.remoteModel ?? remote);
  assert.equal(await p.evaluate(() => window.__state.activeSession), state.activeSession ?? 'chat-one');
});

test('a failed Q38 load shows the error without clearing the chat routing choice', async t => {
  const p = await pendingQ38(t);
  await p.evaluate(() => window.__finishNative(false));
  const toast = p.locator('[aria-live="polite"] [data-tone="error"] .st-toast__title');
  await toast.waitFor();
  assert.equal(await toast.innerText(), 'Model load failed');
  await apiChip(p).waitFor();
  assert.deepEqual(await p.evaluate(() => window.__actions), [load]);
  assert.deepEqual(await p.evaluate(() => window.__selections), [remote]);
  assert.deepEqual(await p.evaluate(() => window.__state.remoteModel), remote);
  assert.equal(await p.evaluate(() => window.__native.defaultId), running.id);
});

test('an unserved or forgotten GGUF stays out of the picker even with an explicit backend', async t => {
  const p = await fixture(t, { backend: 'PrismML', served: false, native: { ...nativeFixture, forgotten: ['q38'] } });
  await open(p);
  await p.getByRole('menuitemradio', { name: /Other native/ }).waitFor();
  assert.equal(await imported(p).count(), 0);
  assert.equal(await p.getByRole('menuitem', { name: /Q38 test/ }).count(), 0);
  assert.equal(await p.getByRole('menuitem', { name: /Remote API/ }).count(), 0);
  await apiTab(p);
  const cloud = p.getByRole('menuitem', { name: /Remote API/ });
  assert.equal(await cloud.count(), 1);
  await cloud.click();
  await apiChip(p).waitFor();
  await open(p);
  await localTab(p);
  // The legacy layout also lists generic GGUFs. Prove that both exclusions hold there.
  await p.getByRole('menuitemradio', { name: /Other native/ }).waitFor();
  assert.equal(await imported(p).count(), 0);
  assert.equal(await p.getByRole('menuitem', { name: /Q38 test/ }).count(), 0);
  assert.deepEqual(await p.evaluate(() => [window.__actions, window.__loads]), [[], []]);
});
