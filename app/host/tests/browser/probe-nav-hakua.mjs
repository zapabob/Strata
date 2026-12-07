/** Ground truth: what the REAL app at 127.0.0.1:47831 renders for the Hakua nav button. */
import {chromium} from 'playwright-core';
import {existsSync} from 'node:fs';

const executable=process.env.STRATA_BROWSER_EXECUTABLE??'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe';
if(!existsSync(executable))throw new Error('Set STRATA_BROWSER_EXECUTABLE');
const browser=await chromium.launch({executablePath:executable,headless:true});
try{
  const page=await browser.newPage();
  await page.goto('http://127.0.0.1:47831/',{waitUntil:'domcontentloaded',timeout:30000});
  await page.waitForTimeout(6000);
  const probe=await page.evaluate(async()=>{
    const api=await fetch('/api/native').then(r=>r.json()).catch(e=>({error:String(e)}));
    return {
      navHakua:!!document.querySelector('.nav-hakua'),
      bundle:[...document.querySelectorAll('script[src]')].map(s=>s.getAttribute('src')),
      caps:api?.capabilities??null,
      instances:(api?.instances??[]).map(i=>({id:i.id,model:i.model,status:i.status})),
      defaultId:api?.defaultId??null
    };
  });
  console.log(JSON.stringify(probe,null,1));
}catch(e){console.log('PROBE FAILED: '+e);}
finally{await browser.close();}
