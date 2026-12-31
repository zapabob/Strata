'use strict';
const fs = require('node:fs');
const {join, resolve} = require('node:path');
const {createHash, randomUUID} = require('node:crypto');
const assert = require('node:assert/strict');
const sha = data => createHash('sha256').update(data).digest('hex');
const before = '16bbe7d06be377ddb29b1a3adc49ad697d8d04163af2de654749f8333523e152';
const after = '8866c459f3c59a42ab54f5853c9af6171e3c0219bb50fa7d15ac3738ad0d953c';
const root = resolve(process.env.LOCALAPPDATA, 'Strata');
const source = join(root, 'components', 'engine', '0.20.1-windows-x86_64-cuda-cuda13');
const dest = join(root, 'engine-muse-tp2');
const target = join(dest, 'strata.exe');
const mode = process.argv[2];
assert(['check','apply','restore'].includes(mode), 'Choose check, apply or restore');
const read = path => {
  assert(fs.lstatSync(path).isFile(), 'Expected regular file: '+path);
  return fs.readFileSync(path);
};
function fileHash(path) {
  assert(fs.lstatSync(path).isFile(),'Expected regular file: '+path);
  const fd=fs.openSync(path,'r'), h=createHash('sha256'), buf=Buffer.alloc(1024*1024);
  try {
    for(let n;(n=fs.readSync(fd,buf,0,buf.length,null))>0;) h.update(buf.subarray(0,n));
    return h.digest('hex');
  } finally {fs.closeSync(fd);}
}
const parse = bytes => JSON.parse(bytes.toString('utf8').replace(/^\uFEFF/, ''));
const write = (path, bytes, previous) => {
  const tmp = path+'.'+randomUUID()+'.tmp';
  fs.writeFileSync(tmp, bytes, {flag:'wx'});
  try {
    assert(fileHash(tmp)===sha(bytes), 'Write verification failed');
    if (previous) assert(sha(read(path))===sha(previous), 'Settings changed, retry after closing Strata');
    else assert(!fs.existsSync(path), 'File already exists');
    fs.renameSync(tmp, path);
  } finally { if (fs.existsSync(tmp)) fs.unlinkSync(tmp); }
};
function reconstruct(source,before,after,file,size,exe) {
  const path=join(source,'strata.exe'), patch=join(__dirname,file);
  assert(fileHash(path)===before, 'Unsupported engine. Expected original Windows CUDA 13 v0.20.1');
  const expected=file==='tp2.delta'?'ea9b007dd7d56bf04af20cc8e6c286126316e0d582789cf36080637f225aa863':
    '8d19b975f05505b9dafe542c3be619620c94b1dc11fe7fbe256374ee8a1952b5';
  assert(fileHash(patch)===expected,'Corrupt delta. Extract the archive again.');
  const tmp=exe+'.'+randomUUID()+'.tmp';
  const base=fs.openSync(path,'r'), delta=fs.openSync(patch,'r');
  const header=Buffer.alloc(8), chunk=Buffer.alloc(1024*1024), hash=createHash('sha256');
  const limit=fs.fstatSync(delta).size;
  let pos=0,end=0,out;
  try {
    if(mode==='apply' && !fs.existsSync(exe)) out=fs.openSync(tmp,'wx');
    while(pos<limit) {
      assert(fs.readSync(delta,header,0,8,pos)===8,'Truncated delta');
      const offset=header.readUInt32LE(0), length=header.readUInt32LE(4);
      pos+=8;
      const literal=offset===0xffffffff, start=literal?pos:offset;
      assert(length && end+length<=size,'Invalid delta');
      for(let i=0;i<length;) {
        const n=Math.min(chunk.length,length-i);
        assert(fs.readSync(literal?delta:base,chunk,0,n,start+i)===n,'Truncated input');
        hash.update(chunk.subarray(0,n));
        if(out!==undefined) assert(fs.writeSync(out,chunk,0,n)===n,'Short write');
        i+=n;
      }
      end+=length;
      if(literal) pos+=length;
    }
    assert(end===size && hash.digest('hex')===after,'Engine verification failed');
    if(out!==undefined) {
      fs.closeSync(out);
      out=undefined;
      assert(fileHash(tmp)===after && !fs.existsSync(exe),'Engine write failed');
      fs.renameSync(tmp,exe);
    }
  } finally {
    if(out!==undefined) fs.closeSync(out);
    fs.closeSync(delta);
    fs.closeSync(base);
    if(fs.existsSync(tmp)) fs.unlinkSync(tmp);
  }
}
const model = join(root,'install','strata-glimmer-chips-ud-iq4_xs.json');
const backup = model+'.pre-tp2-patch2';
const raw=read(model), cfg=parse(raw);
assert(cfg.arch==='muse-glimmer' && cfg.family==='glimmer','Unsupported model');
assert(cfg.exe==='component:strata-glimmer' || cfg.exe===target,'Custom engine, refusing to overwrite');
if(fs.existsSync(dest)) assert(fs.lstatSync(dest).isDirectory(), 'Unexpected engine directory');
const active=cfg.exe===target;
if(mode==='restore') {
  if(active) {
    const original=read(backup), prior=parse(original);
    assert(prior.exe==='component:strata-glimmer' && prior.arch===cfg.arch,'Invalid backup');
    // Preserve settings changed after installation.
    for(const k of ['exe','cwd','lib_dirs']) {
      if(Object.hasOwn(prior,k)) cfg[k]=prior[k]; else delete cfg[k];
    }
    const restored=JSON.stringify(cfg)===JSON.stringify(prior)?original:Buffer.from(JSON.stringify(cfg,null,2));
    write(model,restored,raw);
  }
  console.log('Original engine selected. Inactive files retained.');
} else {
  const engines=[[source,dest,before,after,'tp2.delta',517240832]];
  const q4=join(root,'components','shapes','q4_lite','engine','0.20.1-windows-x86_64-cuda-cuda13');
  if(fs.existsSync(q4)) engines.push([q4,join(root,'engine-muse-tp2-q4'),
    '1793c7100d8a86538ccb54b8d0ca8cfbc5d6995705ab8c640a89c7b2c49bd191',
    'f802d402203e014d62bb165af45334ee7b6a3e233fb0318145c7585e2ab7ed9b','q4.delta',529690112]);
  for(const [base,dir,oldHash,newHash,file,length] of engines) {
    const exe=join(dir,'strata.exe');
    if(fs.existsSync(dir)) assert(fs.lstatSync(dir).isDirectory(),'Unexpected path');
    if(mode==='apply' && !fs.existsSync(dir)) fs.mkdirSync(dir);
    reconstruct(base,oldHash,newHash,file,length,exe);
    if(fs.existsSync(exe)) assert(fileHash(exe)===newHash,'Unexpected patched engine');
    if(mode==='apply') {

      for(const [name,hash] of Object.entries({
        'cublas64_13.dll':'5add17ca3a604bc2ab87dae529bfeee92d03ff02d080356a8a063c8cda59d935',
        'cublasLt64_13.dll':'b956f770feb0005a087a7c8f7becf0c2f51496997dc4bbc3080f4a4feee16a03',
        'cudart64_13.dll':'c159ce7fddfbcbdc87b91502c8c1d85a882204ed898300eccdff3d5e1093a773'
      })) {
        const dst=join(dir,name), src=join(source,name);
        assert(fileHash(src)===hash,'Unexpected CUDA library: '+name);
        if(!fs.existsSync(dst)) {
          const tmp=dst+'.'+randomUUID()+'.tmp';
          fs.copyFileSync(src,tmp,fs.constants.COPYFILE_EXCL);
          try {
            assert(fileHash(tmp)===hash,'Copy failed: '+name);
            fs.renameSync(tmp,dst);
          } finally {if(fs.existsSync(tmp)) fs.unlinkSync(tmp);}
        }
        assert(fileHash(dst)===hash,'Modified CUDA library: '+name);
      }

      assert(fileHash(exe)===newHash,"Engine write failed");
    }
    console.log(file,'verified',newHash);
  }
  if(mode==='apply') {
    if(!active) {
      if(!fs.existsSync(backup)) write(backup,raw);
      const prior=parse(read(backup));
      for(const key of ['exe','cwd','lib_dirs']) assert.deepEqual(prior[key],cfg[key]);
      Object.assign(cfg,{exe:target,cwd:dest,lib_dirs:[dest]});
      write(model,Buffer.from(JSON.stringify(cfg,null,2)),raw);
    }
  }
  console.log('Verified '+after, mode==='apply'||active?'Patch selected':'Original selected');
  if(cfg.env?.GLIMMER_PSEUDO_SLI==='0') console.warn('Explicit TP2 opt-out preserved.');
}
