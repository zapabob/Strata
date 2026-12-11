import test from 'node:test';
import assert from 'node:assert/strict';
import {mkdtempSync,rmSync,writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {tmpdir} from 'node:os';
import {transitionRefusal, recordSuccess, forgetSuccess} from '../server/serve-lifecycle.mjs';
import {speechInput} from '../server/speech.mjs';
import {nativeFixture,finishJob} from './helpers/native-fixture.mjs';

test('model switching refuses active chats, pending requests, and concurrent starts or stops',()=>{
 const state={native:{jobs:[],instances:[]},requests:[]};
 assert.equal(transitionRefusal(state),null);
 for(const patch of [{changing:true},{storage:true},{turns:1},{memory:true},{busy:true},
  {requests:[{state:'queued'}]},{requests:[{state:'generating'}]},
  {native:{jobs:[{state:'cancelling'}],instances:[]}},
  ...['loading','unloading','ready'].map(status=>({native:{jobs:[],instances:[{status,phase:'generating'}]}}))])
   assert.match(transitionRefusal({...state,...patch}),/wait|finish/i);
});
test('recent successes deduplicate and forget without changing the original list',()=>{
 const first=recordSuccess([], 'a','1');
 const list=recordSuccess(recordSuccess(first,'b','2'),'a','3');
 assert.deepEqual(list,[{id:'a',servedAt:'3'},{id:'b',servedAt:'2'}]);
 assert.deepEqual(forgetSuccess(list,'a'),[{id:'b',servedAt:'2'}]);
 assert.equal(list.length,2);
 assert.equal(first[0].servedAt,'1');
});
test('native catalog records a ready model, survives unloading and forgets metadata only',async t=>{
 const fixture=nativeFixture();
 t.after(()=>fixture.cleanup());
 const control=fixture.control,model='iq2_xs';
 await control.refresh(true);
 assert.deepEqual(control.state().served,[]);
 const run=await finishJob(control,control.operation('load',{model}).id);
 assert.equal(run.state,'done',run.error);
 assert.equal(control.state().served[0].id,model);
 await control.unload(run.result.instanceId);
 assert.equal(control.state().served[0].id,model);
 control.forgetServed(model);
 assert.deepEqual(control.state().served,[]);
 assert.ok(control.state().forgotten.includes(model));
 assert.ok(control.state().installed.models.some(m=>m.model===model));
 const again=await finishJob(control,control.operation('load',{model}).id);
 assert.equal(again.state,'done',again.error);
 assert.equal(control.state().served[0].id,model);
 assert.ok(!control.state().forgotten.includes(model));
});
test('TTS only passes local files and fixed CPU arguments. Text remains on stdin.',t=>{
 const dir=mkdtempSync(join(tmpdir(),'strata-speech-'));
 t.after(()=>rmSync(dir,{force:true,recursive:true}));
 const model=join(dir,'model name.gguf'),voiceFile=join(dir,'speaker.voice.gguf');
 writeFileSync(model,'GGUF');writeFileSync(voiceFile,'GGUF');
 const req={model,voice:'ono_anna',language:'ja',text:'--version こんにちは'};
 const result=speechInput(req);
 assert.deepEqual(result.args,['tts',model,'--device','cpu','--threads','4','--voice','ono_anna','--language','ja']);
 assert.equal(result.text,'--version こんにちは\n');
 assert.ok(speechInput({...req,voiceFile,language:''}).args.includes('ono_anna='+voiceFile));
 for(const patch of [{text:''},{text:'x'.repeat(2001)},{model:'model.gguf'},{model:'https://bad.invalid/model.gguf'},
  {voice:'--help'},{language:'ja\n'},{voiceFile:'broken.wav'}])assert.throws(()=>speechInput({...req,...patch}));
});
