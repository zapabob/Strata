// Reversible overlay for the immutable Windows v0.20.0 release. No network or model access.
'use strict';
const fs = require('node:fs');
const path = require('node:path');
const {createHash, randomUUID} = require('node:crypto');
const original = '5cc2eba7e6f5b12ba1c89c1e89463d0d8c4e498269beab45e232417437b8f9d0';
const patched = '59904ea6fc69b89f7a2391114995cfe8db4e3350a329db6998d9ded0381a89ad';
const hash = data => createHash('sha256').update(data).digest('hex');
const asset = 'assets/ModelRun-QgPvEbdI.js';
const root = __dirname;
const target = path.join(root, 'host/dist', asset);
const mode = process.argv[2];
if (!['apply','restore','check'].includes(mode)) throw Error('Expected apply, restore or check');
for (const part of ['host','host/dist','host/dist/assets','host/dist/'+asset]) {
  if (fs.lstatSync(path.join(root,part)).isSymbolicLink()) throw Error('Unexpected link: '+part);
}
const record = JSON.parse(fs.readFileSync(path.join(root,'host/dist/release-build.json'),'utf8'));
if (record.assets?.[asset] !== original) throw Error('Unsupported Strata build');
const before = fs.readFileSync(target);
const current = hash(before);
if (![original,patched].includes(current)) throw Error('Unrecognised file. Nothing changed.');
const desired = mode === 'apply' ? patched : original;
if (mode !== 'check' && current !== desired) {
  const from = '?.catalog?.families.length';
  const to = '?.catalog?.families?.length';
  const next = Buffer.from(before.toString('utf8').replace(...(mode === 'apply' ? [from,to] : [to,from])));
  if (hash(next) !== desired) throw Error('Unexpected patch result');
  const staged = target+'.'+randomUUID()+'.tmp';
  try {
    fs.writeFileSync(staged,next,{flag:'wx',flush:true});
    if (hash(fs.readFileSync(staged)) !== desired || hash(fs.readFileSync(target)) !== current)
      throw Error('Files changed during patching');
    fs.renameSync(staged,target);
  } finally {
    fs.rmSync(staged,{force:true});
  }
}
const result = hash(fs.readFileSync(target));
if (result !== (mode === 'check' ? current : desired)) throw Error('Verification failed');
console.log('Strata v0.20.0 catalog: '+(result === patched ? 'PATCHED' : 'ORIGINAL')+'  '+result);
