import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {join,resolve} from 'node:path';
import {mkdirSync,readFileSync,writeFileSync} from 'node:fs';
const spec=JSON.parse(readFileSync(join(import.meta.dirname,'speech-source.json')));
const [source,build]=process.argv.slice(2);
if (!source || !build) throw new Error('Pass the speech.cpp checkout and CMake build directory.');
const git=(cwd,...args)=>execFileSync('git',args,{cwd,encoding:'utf8'}).trim();
for(const [dir,head] of [[source,spec.commit],[join(source,'ggml'),spec.ggml]]) {
  if(git(dir,'rev-parse','HEAD')!==head || git(dir,'status','--porcelain'))throw new Error('Unexpected speech.cpp source');
}
if(process.argv.includes('--build')){
  execFileSync('cmake',['-S',source,'-B',build,'-G','Visual Studio 17 2022','-A','x64','-DGGML_NATIVE=OFF','-DGGML_OPENMP=OFF','-DGGML_CUDA=OFF','-DGGML_VULKAN=OFF','-DBUILD_SHARED_LIBS=OFF'],{stdio:'inherit'});
  execFileSync('cmake',['--build',build,'--config','Release','--target','speech-cli','--parallel','5'],{stdio:'inherit'});
}
const dest=resolve(import.meta.dirname,'../src-tauri/resources/harness/speech');
const copy=(path,name,sha)=>{
  const bytes=readFileSync(path);
  if(createHash('sha256').update(bytes).digest('hex')!==sha)throw new Error('Unexpected speech.cpp file '+name);
  writeFileSync(join(dest,name),bytes);
};
mkdirSync(dest,{recursive:true});
for(const [file,sha] of Object.entries(spec.licenses))copy(join(source,file),file.replaceAll('/','-')+'.txt',sha);
copy(join(build,'Release/speech.exe'),'speech.exe',spec.sha256);
writeFileSync(join(dest,'SOURCE.json'),JSON.stringify(spec,null,2)+'\n');
