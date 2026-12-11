import test from 'node:test';
import assert from 'node:assert/strict';
import { compactPlain } from '../server/plain-compaction.mjs';

const history = Array.from({length:16}, (_,i) => ({role:i%2?'assistant':'user',content:'text '.repeat(240)}));
test('plain chat checkpoints summarize whole pairs on crossing the chosen mark', async () => {
  for (const ratio of [.6,.7,.8]) {
    const args={history,message:'next',context:10000,ratio,summarize:async (older,limit)=>{
      assert.equal(older.length%2,0);assert.ok(limit<2000);return 'A short checkpoint.';
    }};
    assert.equal(await compactPlain({...args,used:ratio*10000-100}),null);
    const result=await compactPlain({...args,used:ratio*10000});
    assert.match(result.summary,/short checkpoint/);
    assert.deepEqual(result.history.slice(1),history.slice(result.count));
    assert.equal(history.length,16);
  }
});
test('a failed, oversized or multimodal summary does not replace the conversation',async()=>{
  const args={history,message:'next',context:10000,ratio:.6,used:7200};
  for (const text of ['', 'x'.repeat(50000)]) assert.equal(await compactPlain({...args,summarize:async()=>text}),null);
  assert.equal(await compactPlain({...args,history:[...history,{role:'user',content:[]}]}),null);
});
