import assert from 'node:assert/strict';
import test from 'node:test';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { createModelProviders } from '../server/model-providers.mjs';

const form = { kind:'custom', name:'Mock', protocol:'openai-chat', baseUrl:'https://api.example.org/v1', models:[{id:'mock'}] };
function fixture(t) {
  const directory = mkdtempSync(join(tmpdir(), 'strata-provider-env-'));
  t.after(() => rmSync(directory, {recursive:true,force:true}));
  const file = join(directory,'model-providers.json'), values = new Map();
  const env = (op,name,value) => {
    assert.match(name,/^STRATA_CLOUD_[0-9A-F]{32}_[0-9A-F]{24}_API_KEY$/);
    if (op === 'create') values.set(name,value);
    if (op === 'remove') values.delete(name);
    return values.get(name) ?? '';
  };
  return {file, values, env, read:()=>JSON.parse(readFileSync(file,'utf8')),
    open:(environment=env)=>createModelProviders({directory,environment})};
}
test('provider keys survive reopen, rotate, clear and delete without serializing secrets', t=>{
  const f=fixture(t), app=f.open();
  const row=app.save({...form,apiKey:'synthetic-private'}).connections[0];
  assert.ok(row.apiKeySet && !('apiKeyEnv' in row) && !('apiKey' in row));
  assert.ok(!readFileSync(f.file,'utf8').includes('synthetic-private'));
  const [disk]=f.read();
  assert.equal('apiKey' in disk,false);
  assert.equal(f.values.get(disk.apiKeyEnv),'synthetic-private');
  const next=f.open();
  assert.equal(next.resolve({connectionId:row.id,modelId:'mock'}).connection.apiKey,'synthetic-private');
  next.save({...row,apiKey:''});
  assert.equal(f.read()[0].apiKeyEnv,disk.apiKeyEnv);
  next.save({...row,apiKey:'new-private'});
  assert.equal(f.values.size,1);
  assert.equal(f.values.has(disk.apiKeyEnv),false);
  next.save({...row,clearKey:true});
  assert.equal(f.values.size,0);
  next.save({...row,apiKey:'third-private'});
  next.remove(row.id);
  assert.equal(f.values.size,0);
});
test('legacy migration verifies readback, retains original on failure and rejects redirected references', t=>{
  const f=fixture(t);
  const old=[{...form,id:'one',apiKey:'synthetic-legacy'}];
  writeFileSync(f.file, JSON.stringify(old));
  f.open((op,name,value)=>{ const result=f.env(op,name,value); return op==='create'?'wrong':result; });
  assert.deepEqual(f.read(),old);
  assert.equal(f.values.size,0);
  const app=f.open();
  assert.equal(app.withSecrets()[0].apiKey,'synthetic-legacy');
  const [migrated]=f.read();
  assert.equal('apiKey' in migrated,false);
  for (const patch of [{baseUrl:'https://other.example/v1'}, {apiKeyEnv:'PATH'}, {protocol:'anthropic'}]) {
    writeFileSync(f.file,JSON.stringify([{...migrated,...patch}]));
    const changed=f.open();
    assert.deepEqual(changed.withSecrets(),[]);
    assert.equal(changed.list().connections[0].apiKeySet,false);
    assert.throws(()=>changed.resolve({connectionId:'one',modelId:'mock'}), /unavailable/);
  }
});
test('a failed rotation leaves the last usable connection intact', t=>{
  const f=fixture(t);
  const app=f.open((op,...args)=>{if(op==='create' && f.values.size) throw new Error('unavailable'); return f.env(op,...args);});
  const row=app.save({...form,apiKey:'first-private'}).connections[0];
  const before=f.read();
  assert.throws(()=>app.save({...row,apiKey:'second-private'}),/unavailable/);
  assert.deepEqual(f.read(),before);
  assert.equal(f.open().withSecrets()[0].apiKey,'first-private');
});

test('environment read failure leaves the reference intact and blocks unauthenticated use', t=>{
  const f=fixture(t);
  const row=f.open().save({...form,apiKey:'synthetic'}).connections[0];
  const before=f.read();
  const app=f.open(()=>{throw new Error('unavailable');});
  assert.equal(app.list().connections[0].apiKeySet,false);
  assert.deepEqual(app.withSecrets(),[]);
  assert.throws(()=>app.save({...row,apiKey:''}),/unavailable/);
  assert.deepEqual(f.read(),before);
  assert.equal(f.open().withSecrets()[0].apiKey,'synthetic');
});
