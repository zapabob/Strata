/** Playwright drives the production settings controls against the Host's own settings reader and writer.
 * The model, browser profile and API transport are disposable. No tokenizer, weights or HF request is needed. */
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { createServer } from 'node:http';
import { once } from 'node:events';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import test from 'node:test';
import { build } from 'esbuild';
import { chromium } from 'playwright-core';
import { TEST_BROWSER_LAUNCH_TIMEOUT_MS, testBrowserEnvironment, testBrowserExecutable } from './helpers/browser-executable.mjs';

// Capture the browser environment before isolate-profile replaces the Host's profile paths on Windows.
const browserEnv = testBrowserEnvironment();
const { fixture } = await import('./helpers/native-settings-fixture.mjs');

test('Muse settings save, reload in Japanese, and disable remote Engram without changing vision or KV', {timeout: 180000}, async t => {
  const args = ['--model','local.gguf','--mmproj','vision.gguf','--vision-mode','cpu','--kv','auto'];
  const f = fixture({ arch: 'muse-glimmer', exe: 'component:strata-glimmer', args, drafting: 'off' });
  t.after(async () => { await f.native.close(); f.cleanup(); });
  await f.native.refresh(true);
  const model = 'q2_0';
  const native = {
    available: true, jobs: [], instances: [], defaultId: null, capabilities: {},
    catalog: { families: [{family:'glimmer', sizes:[{id:model, model:'IQ4_XS'}]}] },
  };
  const output = await build({
    stdin: { resolveDir: resolve(import.meta.dirname, '..'), loader: 'tsx', contents: `
      import {createRoot} from 'react-dom/client';
      import {NativeSettings} from './src/components/NativeSettings';
      import {applyNativeEvent} from './src/lib/native';
      import {setTranslationLanguage} from './src/lib/i18n';
      import './src/styles/kit/tokens.css';
      import './src/styles/kit/components.css';
      await setTranslationLanguage(location.search === '?ja' ? 'ja' : 'en');
      applyNativeEvent(${JSON.stringify(native)});
      createRoot(document.getElementById('root')).render(<NativeSettings model="${model}"/>);
    ` },
    jsx:'automatic', bundle:true, write:false, format:'esm', outfile:'fixture.js',
    define:{'process.env.NODE_ENV':'"production"'}, external:['/fonts/*'],
  });
  const script = output.outputFiles.find(file => file.path.endsWith('.js')).contents;
  const css = output.outputFiles.find(file => file.path.endsWith('.css')).contents;
  // Every navigation reloads the same bundle. Verify the bytes in the browser
  // as well, so a damaged reload is distinguishable from a missing control.
  const integrity = 'sha256-' + createHash('sha256').update(script).digest('base64');
  const browser = await chromium.launch({
    executablePath:testBrowserExecutable(), env:browserEnv, timeout:TEST_BROWSER_LAUNCH_TIMEOUT_MS,
    args:['--disable-gpu','--disable-background-networking'],
  });
  t.after(() => browser.close());
  const page = await browser.newPage({ locale:'en-US', viewport:{width:1280,height:900} });
  page.setDefaultTimeout(20000);
  const errors = [], writes = [];
  const endpoint = '/api/native/models/' + model + '/settings';
  const server = createServer((req, res) => {
    const path = req.url.split('?')[0];
    if (path === '/') {
      res.writeHead(200, {'content-type':'text/html'});
      return res.end('<!doctype html><meta charset="utf-8"><link rel="stylesheet" href="/fixture.css"><div id="root"></div><script type="module" integrity="' + integrity + '" src="/fixture.js"></script>');
    }
    if (path === '/fixture.js') { res.writeHead(200, {'content-type':'text/javascript'}); return res.end(script); }
    if (path === '/fixture.css') { res.writeHead(200, {'content-type':'text/css'}); return res.end(css); }
    res.writeHead(204);
    res.end();
  });
  server.listen(0,'127.0.0.1');
  await once(server,'listening');
  t.after(() => server.close());
  const origin = 'http://127.0.0.1:' + server.address().port;
  t.after(() => { if (errors.length) t.diagnostic(JSON.stringify(errors)); });
  page.on('pageerror', error => errors.push(error.stack || error.message));
  page.on('requestfailed', request => {
    if (request.url() === origin + '/fixture.js') errors.push(request.failure()?.errorText || 'Bundle request failed');
  });
  page.on('console', msg => {
    if (msg.type() === 'error' && msg.text().includes('integrity')) errors.push(msg.text());
  });
  await page.route('**/*', async route => {
    const request = route.request(), url = new URL(request.url());
    if (url.origin !== origin) {
      errors.push('External request to ' + url.hostname);
      return route.abort();
    }
    const path = url.pathname;
    if (!path.startsWith('/api/')) return route.continue();
    if (path === '/api/native') return route.fulfill({json:native});
    if (path === endpoint) {
      try {
        if (request.method() === 'GET') return route.fulfill({json:{
          ...f.native.settings(model), ...await f.native.settingsKv(model),
        }});
        assert.equal(request.method(), 'PATCH');
        const patch = request.postDataJSON();
        const result = await f.native.saveChecked(model, patch);
        writes.push(patch);
        return route.fulfill({json:result});
      } catch (error) {
        errors.push(error.message);
        return route.fulfill({status:400,json:{error:error.message}});
      }
    }
    errors.push('Unexpected API path ' + path);
    return route.fulfill({status:204});
  });
  const stored = () => JSON.parse(readFileSync(f.path, 'utf8'));
  const control = (role, name) => page.getByRole(role, {name,exact:true});
  async function open(locale) {
    const [response] = await Promise.all([
      page.waitForResponse(r => new URL(r.url()).pathname === endpoint && r.request().method() === 'GET'),
      page.goto(origin + '/?' + locale, {waitUntil:'load'}),
    ]);
    assert.ok(response.ok(), errors.join('\n'));
    assert.deepEqual(errors, []);
    await page.locator('details.native-settings > summary').click();
    await page.getByRole('combobox', {name:locale === 'ja' ? 'テキストの先読み' : 'Text lookahead'}).waitFor();
    assert.deepEqual(errors, []);
  }
  async function choose(label, name) {
    await control('combobox',label).click();
    await control('option',name).click();
  }
  async function save(locale = 'en') {
    const saved = page.waitForResponse(r => new URL(r.url()).pathname === endpoint && r.request().method() === 'PATCH');
    await control('button',locale === 'ja' ? '設定を保存' : 'Save settings').click();
    assert.ok((await saved).ok(), errors.join('\n'));
    await page.getByText(locale === 'ja' ? /保存しました。設定を適用するにはモデルを再度/ : /Saved\. Load the model again/).first().waitFor();
    assert.deepEqual(stored().args, args);
    assert.equal(stored().drafting, 'off');
    assert.deepEqual(errors, []);
  }

  const map = 'D:/local/変換 表.q4d4', adapter = 'D:/local/muse.gguf';
  const source = 'DSV4.1 Engram source', lookahead = 'Text lookahead';
  const shard = control('textbox','DSV4.1 Engram Q8_0 file (.gguf_file / shard3)');
  await open('en');
  assert.equal(writes.length, 0);
  assert.equal(stored().dsv41_engram_dtype, undefined);
  await choose(lookahead,'Standard suffix');
  await choose(lookahead,'Muse extended');
  await control('combobox',source).click();
  assert.equal(await control('option','BF16 (DSV4.1)').count(), 0);
  await control('option','Local Q8_0').click();
  await shard.waitFor();
  await choose(source,'Hugging Face Q8_0 (range reads)');
  await shard.waitFor({state:'detached'});
  await page.getByText(/Row addresses depend on your input/).first().waitFor();
  await control('textbox','Q4D4 tokenizer map').fill(map);
  await control('textbox','DSV4.1 Engram adapter file').fill(adapter);
  await save();
  assert.equal(stored().dsv41_engram_dtype,'hf-q8');
  assert.equal(stored().glimmer_lookahead,'muse');
  assert.equal(stored().q4d4_map,map);
  assert.equal(stored().dsv41_engram_corr,adapter);

  await page.setViewportSize({width:390,height:844});
  await open('ja');
  assert.match(await control('combobox','テキストの先読み').innerText(), /拡張（Muse）/);
  assert.match(await control('combobox','DSV4.1 Engram の取得先').innerText(), /必要な行のみ/);
  assert.equal(await control('textbox','Q4D4 トークナイザー変換表').inputValue(),map);
  await page.getByText(/取得先には入力によって変わる行の位置が伝わります/).first().waitFor();
  await page.setViewportSize({width:1280,height:900});
  await open('en');
  await choose(source,'Off');
  await choose(lookahead,'Off');
  await save();
  assert.equal(stored().dsv41_engram_dtype,'off');
  assert.equal(stored().glimmer_lookahead,'off');
  await open('en');
  await choose(lookahead,'Auto');
  await save();
  assert.equal(stored().glimmer_lookahead,undefined);
  assert.equal(stored().dsv41_engram_dtype,'off');
  const cache = 'Muse resident KV (experimental)';
  await open('en');
  await choose(cache,'Score all pages');
  await save();
  assert.equal(stored().glimmer_resident_kv,'all');
  await page.setViewportSize({width:390,height:844});
  await open('ja');
  assert.match(await control('combobox','Muse 常駐KV（実験機能）').innerText(), /全ページを採点/);
  await choose('Muse 常駐KV（実験機能）','256ページずつ巡回');
  await page.getByText(/スパースデコードでは回答が変わる/).first().waitFor();
  await save('ja');
  assert.equal(stored().glimmer_resident_kv,'rotate256');
  await page.setViewportSize({width:1280,height:900});
  await open('en');
  assert.match(await control('combobox',cache).innerText(), /Rotate through 256 pages/);
  await choose(cache,'Off');
  await save();
  assert.equal(stored().glimmer_resident_kv,undefined);
  await open('en');
  assert.match(await control('combobox',cache).innerText(), /^Off$/);
  assert.equal(writes.length,6);
  assert.deepEqual(errors,[]);
});
