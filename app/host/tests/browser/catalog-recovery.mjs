import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
import {build} from 'esbuild';
import {chromium} from 'playwright-core';
import {testBrowserExecutable} from '../helpers/browser-executable.mjs';

const snapshot = {
  available:true, jobs:[], instances:[], fields:[], capabilities:{}, catalog:{contexts:[]},
  installed:{models:[],data_folder:'',engine:{version:null}}
};
const script = await build({
  stdin: {resolveDir:fileURLToPath(new URL('../../',import.meta.url)),loader:'tsx',contents:`
    import {createRoot} from 'react-dom/client';
    import {flushSync} from 'react-dom';
    import {NativeModels} from './src/components/NativeModels';
    import {applyNativeEvent} from './src/lib/native';
    import {setTranslationLanguage} from './src/lib/i18n';
    await setTranslationLanguage('en');
    const native = ${JSON.stringify(snapshot)};
    window.pushCatalog = catalog => flushSync(() => applyNativeEvent({...native,catalog}));
    window.pushCatalog(native.catalog);
    createRoot(document.querySelector('#root')).render(<NativeModels/>);
  `},
  write:false, bundle:true, format:'esm', jsx:'automatic', loader:{'.css':'empty','.svg':'dataurl'},
  define:{'process.env.NODE_ENV':'"production"'}
});
const browser=await chromium.launch({executablePath:testBrowserExecutable(),headless:true});
try {
  const page=await browser.newPage({serviceWorkers:'block'});
  page.setDefaultTimeout(6000);
  const errors=[];
  page.on('pageerror', e=>{errors.push(e.message);console.error(e.message)});
  const origin='http://127.0.0.1:8081';
  let probes=0;
  await page.route('**/*',route=>{
    const url=new URL(route.request().url());
    if(url.origin!==origin)return route.abort();
    if(url.pathname==='/')return route.fulfill({contentType:'text/html',body:'<div id="root"></div><script type="module" src="/catalog.js"></script>'});
    if(url.pathname==='/catalog.js')return route.fulfill({contentType:'text/javascript',body:script.outputFiles[0].text});
    if(url.pathname==='/api/native')return route.fulfill({json:snapshot});
    if(url.pathname==='/api/benchmarks/muse')return route.fulfill({json:++probes===1?[]:['dsv41-1214']});
    return route.fulfill({status:404,json:{}});
  });
  // Wait for the initial effect so that only a subsequent catalogue update can expose Muse.
  await Promise.all([page.waitForResponse(origin+'/api/benchmarks/muse'),page.goto(origin)]);
  const empty=page.getByText('No models downloaded yet',{exact:true});
  await empty.waitFor();
  await page.evaluate(()=>window.pushCatalog({contexts:[],families:null}));
  await empty.waitFor();
  await page.evaluate(()=>window.pushCatalog({contexts:[],families:[]}));
  await page.getByRole('button',{name:'Muse MoE / DeepSeek V4.1'}).waitFor();
  assert.equal(probes,2);
  // A family without a release still has a status row, but no current version.
  await page.evaluate(() => {
    window.pushCatalog({contexts:[], families:[{
      family:'muse-glimmer', title:'Muse-Glimmer', available:false,
      unavailable_reason:'No compatible version', sizes:[]
    }]});
    location.hash = '#/models?view=discover';
  });
  const unavailable = page.locator('.model-discover__row .model-discover__unavailable');
  await unavailable.waitFor();
  assert.equal(await unavailable.getAttribute('title'), 'No compatible version');
  assert.deepEqual(errors,[]);
  console.log('PASS missing, null and restored families, Muse button visible');
} finally {await browser.close()}
