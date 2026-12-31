// Offline, reversible fix for the original Hakua 0.20.1 Windows distribution.
'use strict';
const fs = require('node:fs');
const path = require('node:path');
const {createHash, randomUUID} = require('node:crypto');
const hash = data => createHash('sha256').update(data).digest('hex');
const root = path.join(__dirname,'host','dist');
const mode = process.argv[2];
if (!['apply','check','restore'].includes(mode)) throw Error('Expected apply, check or restore');
const asset = 'assets/ModelDiscover-B2xzLQ23.js';
const guard = 'ee.get(o.id)?.readiness?.action!=="engine"';
const map = '<script type="importmap">{"imports":{"/'+asset+'":"/'+asset+'?fix=empty-family-1"}}</script>';
const files = [
  [asset, guard, '(!o||'+guard+')',
    'c8b12a955d67c6912c5e2d619b478a741fd9a7d4fc852fa23b4ebea9c5fd9b01',
    'f34ca4e25edd92e0b085e995409d81ed41404b24d7d51ed1cfd1b2ea7fd12385'],
  ['index.html','<head>','<head>'+map,
    '18a624846f2ece7dff2ab2a3721afb16f26b1625a0376823307e60a3020a58f5',
    '31b73448dd5ac1e4fa9ba722ecd2d19639e0a0a7ac20478afe9b7c31229bc827']
];
for (const part of ['..','.','assets','release-build.json',asset,'index.html']) {
  if (fs.lstatSync(path.join(root,part)).isSymbolicLink()) throw Error('Unexpected link: '+part);
}
const record = JSON.parse(fs.readFileSync(path.join(root,'release-build.json'),'utf8'));
// Preflight both files before replacing either. A partial update can be resumed.
const plan = files.map(([name,from,to,original,patched])=>{
  if (record.assets?.[name] !== original) throw Error('Unsupported Strata build');
  const target = path.join(root,name);
  const before = fs.readFileSync(target);
  const current = hash(before);
  if (![original,patched].includes(current)) throw Error('Unknown file: '+name);
  const desired = mode==='check' ? current : mode==='apply' ? patched : original;
  const next = desired===current ? before : Buffer.from(before.toString('utf8').replace(
    ...(mode==='apply' ? [from,to] : [to,from])));
  if (hash(next)!==desired) throw Error('Invalid transformation: '+name);
  return {target,before,current,desired,next,patched};
});
function replace(target,expected,bytes) {
  const temp = target+'.'+randomUUID()+'.tmp';
  try {
    fs.writeFileSync(temp,bytes,{flag:'wx',flush:true});
    if (hash(fs.readFileSync(temp))!==hash(bytes) || hash(fs.readFileSync(target))!==expected)
      throw Error('File changed during update');
    fs.renameSync(temp,target);
  } finally { fs.rmSync(temp,{force:true}); }
}
const done = [];
try {
  for (const item of plan) if (item.current!==item.desired) {
    replace(item.target,item.current,item.next);
    done.push(item);
  }
  for (const item of plan) if (hash(fs.readFileSync(item.target))!==item.desired)
    throw Error('Verification failed');
} catch (err) {
  for (const item of done.reverse()) replace(item.target,item.desired,item.before);
  throw err;
}
const count = plan.filter(item=>item.desired===item.patched).length;
console.log('Strata v0.20.1 Discover: '+(count===2?'PATCHED':count===0?'ORIGINAL':'PARTIAL - apply or restore'));
if(count===1) process.exitCode=2;
