import test from 'node:test';
import assert from 'node:assert/strict';
import { nativeFixture, finishJob } from './helpers/native-fixture.mjs';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { applyCompanionOptions, companionEngine } from '../server/native-companions.mjs';
import { launchRecord, unchanged } from '../server/local-readiness.mjs';
import { validateNativeSettings } from '../server/native-settings.mjs';
import { resourceSettings, saferStart } from '../server/native-resources.mjs';
import { backendReason } from '../server/model-support.mjs';

const hardware = { gpus: [{index: 0, vram_gb: 32}, {index: 1, vram_gb: 16}] };
const researchSelectors = [
  ['--device', '0'], ['--gpu', '1'], ['--ram-budget-mib', '1024'],
  ['--gpus', '0,1'], ['--gpus', '0000:04:00.0'], ['--gpus=0,1'], ['--gpu=0'],
  ['--julietta-draft', 'draft.jtd1'], ['--muse-log-pages', '128'], ['--engram', 'engram.gguf'],
];
test('Muse research selectors do not activate Glimmer companions or slots', () => {
  const shared = ['--model', 'm.gguf', '--engram-dtype', 'hf-q8', '--engram-corr', 'corr.gguf',
    '--q4d4-map', 'map.q4d4', '--qsa-index', 'off'];
  const routes = researchSelectors.map(args => ({arch:'muse-glimmer', exe:'strata.exe', args}));
  routes.push({exe:'C:\\Models\\STRATA-MUSE-GLIMMER.EXE', args:[]}, {exe:'./strata-muse-glimmer', args:[]});
  for (const route of routes) {
    const before = {...route, args:[...shared, ...route.args], parallel:1, drafting:'off', glimmer_lookahead:'off',
      mtp:false, ui_vision_enabled:false, glimmer_draft:'old.gguf', glimmer_mmproj:'old-reader.gguf'};
    const cfg = {...before};
    applyCompanionOptions(cfg, undefined, hardware, '.');
    assert.deepEqual(cfg.args, [...shared, ...route.args]);
    assert.equal(companionEngine(cfg).shard(cfg), null);
    assert.equal(companionEngine(cfg).choice(cfg), 'off');
    assert.equal(cfg.glimmer_draft, undefined);
    assert.equal(before.glimmer_draft, 'old.gguf');
    assert.equal(before.glimmer_mmproj, 'old-reader.gguf');
  }
});

test('Muse rejects mixed reader flags and explicit image requests before launch', () => {
  const original = {arch:'muse-glimmer', args:['--device', '0'], parallel:1};
  for (const flag of ['--parallel', '--draft', '--kv', '--tp', '--vision-mode', '--mmproj',
    '--glimmer-image', '--batch', '--resident-kv=all', '--slot-cache-mib', '--glimmer-lookahead']) {
    const cfg = {...original, args:[...original.args, flag, '1']};
    assert.throws(() => applyCompanionOptions(cfg, undefined, hardware, '.'), /Muse research/);
  }
  for (const patch of [{parallel:2}, {parallel:0}, {kv:'fp16'}, {ling_mtp:'on'}, {mtp:true},
    {drafting:'dflash2'}, {drafting:'mtp'}, {glimmer_resident_kv:'all'}, {exe:'C:\\test\\STRATA-GLIMMER.EXE'}])
    assert.throws(() => applyCompanionOptions({...original, ...patch}, undefined, hardware, '.'), /Muse research/);
  assert.throws(() => applyCompanionOptions({...original}, 'gpu', hardware, '.'), /Muse research/);
  const user = {...original, user_args:['--gpus','0,1', '--kv','fp16']};
  assert.throws(() => applyCompanionOptions(user, undefined, hardware, '.'), /Muse research/);
  for (const [saved, userId] of [['0,1','2'], ['2','0,1']]) {
    const cfg = {...original, args:['--gpus',saved], user_args:['--gpus',userId]};
    assert.throws(() => applyCompanionOptions(cfg, undefined, hardware, '.'), /Muse research/);
  }
});

test('Glimmer keeps the image runner for a GPU count and honors drafting off', () => {
  const cfg = {arch:'muse-glimmer', exe:'strata.exe', parallel:1, drafting:'off', glimmer_draft:'draft.gguf',
    args:['--gpus', '2', '--draft', 'draft.gguf', '--mmproj','reader.gguf']};
  assert.equal(companionEngine(cfg).choice(cfg), 'off');
  applyCompanionOptions(cfg, 'cpu', hardware, '.');
  assert.deepEqual(cfg.args, ['--gpus','2','--mmproj','reader.gguf','--vision-mode','cpu','--parallel','1']);
});

test('Research Muse load keeps saved paths, denies image-only settings and does not request installation', async t => {
  const f = nativeFixture();
  t.after(f.cleanup);
  const model = 'glimmer-ud-iq4-xs';
  const name = 'strata-' + model + '.json';
  const path = join(f.repo, name);
  const main = join(f.repo, 'main.gguf');
  writeFileSync(main, 'fixture');
  f.catalog.families.push({family:'glimmer',title:'Muse',images:true,
    sizes:[{id:model,model:'UD-IQ4_XS',images:true,installed:true}]});
  f.installed.models.push({model,config:name,model_name:model,context:32768,ready:true});
  const cfg = {model,arch:'muse-glimmer',exe:'component:strata-muse',mtp:false,drafting:'off',
    args:['--model',main,'--gpus','0,1','--ram-budget-mib','2048','--qsa-index','off'],parallel:1,
    glimmer_draft:'dormant.gguf',glimmer_mmproj:'dormant-reader.gguf'};
  writeFileSync(path, JSON.stringify(cfg));
  await f.control.refresh(true);
  for (const values of [{parallel:2},{ling_mtp:'on'},{glimmer_lookahead:'muse'}])
    assert.throws(() => f.control.save(model, {values}), /Muse research/);
  for (const request of [{vision:'cpu'}, {kv:'fp16'}, {values:{ling_mtp:'on'}}])
    assert.throws(() => f.control.operation('load', {model,...request}), /Muse research/);
  assert.deepEqual(JSON.parse(readFileSync(path, 'utf8')), cfg);
  const result = await finishJob(f.control,f.control.operation('load', {model,vision:'no'}).id);
  assert.equal(result.state,'done',result.error);
  const launch = JSON.parse(readFileSync(f.control.resolveInstance(result.result.instanceId).configPath,'utf8'));
  assert.deepEqual(launch.args,cfg.args);
  assert.equal(launch.mtp,false);
  const saved = JSON.parse(readFileSync(path, 'utf8'));
  assert.equal(saved.glimmer_draft,cfg.glimmer_draft);
  assert.equal(saved.glimmer_mmproj,cfg.glimmer_mmproj);
  assert.equal(f.rpcCalls.some(call => call.name === 'strata_install'),false);
});

for (const [arch, fileKey, draftKey, draftFlag, slots] of [
  ['muse-glimmer', 'glimmer_mmproj', 'glimmer_draft', '--draft', 32],
  ['deepseek41', 'dsv41_mmproj', 'dsv41_dspark', '--dspark-gguf', 1],
]) {
  test(arch + ' uses selected GPU capacity and honors explicit vision, drafter and parallel settings', () => {
    const source = {
      arch, gpu: [1], [fileKey]: 'vision.gguf', [draftKey]: 'draft.gguf',
      args: ['--model', 'main.gguf', draftFlag, 'draft.gguf', '--mmproj', 'vision.gguf', '--vision-mode', 'gpu', '--parallel', '4'],
      parallel: arch === 'deepseek41' ? 8 : 32,
    };
    const cfg = {...source};
    applyCompanionOptions(cfg, 'yes', hardware, '.');
    assert.equal(cfg.args[cfg.args.indexOf('--vision-mode') + 1], 'cpu');
    assert.equal(cfg.args[cfg.args.indexOf('--parallel') + 1], String(slots));
    assert.equal(cfg.args.filter(arg => arg === '--parallel').length, 1);
    applyCompanionOptions(cfg, 'gpu', hardware, '.');
    assert.equal(cfg.args[cfg.args.indexOf('--vision-mode') + 1], 'gpu');
    cfg.ling_mtp = 'off';
    applyCompanionOptions(cfg, 'no', hardware, '.');
    assert.equal(companionEngine(cfg).shard(cfg), null);
    assert.equal(cfg[draftKey], undefined);
    assert.equal(cfg.args.includes('draft.gguf'), false);
    assert.equal(cfg.args.includes('--vision-resident'), false);
    assert.equal(cfg.ui_vision_enabled, false);
    assert.equal(source.args.includes('draft.gguf'), true);
    assert.equal(source.args.includes('vision.gguf'), true);
    assert.deepEqual(resourceSettings(cfg, hardware, 'work').args, cfg.args);
    assert.equal(saferStart(cfg, hardware, {}, 'out of memory'), null);
  });
  test(arch + ' settings and load keep the right vision and drafting switches without an install', async t => {
    const f = nativeFixture();
    t.after(f.cleanup);
    const engine = companionEngine({arch});
    const model = engine.family + '-gsq-rco-iq2_xxs';
    const name = 'GSQ-RCO-IQ2_XXS';
    const path = join(f.repo, 'strata-' + model + '.json');
    const main = join(f.repo, 'main.gguf'), vision = join(f.repo, 'vision.gguf'), draft = join(f.repo, 'draft.gguf');
    for (const file of [main, vision, draft]) writeFileSync(file, 'fixture');
    f.catalog.families.push({family:engine.family, title:arch, images:true, sizes:[{id:model, model:name, images:true, installed:true}]});
    f.installed.models.push({model, config:'strata-' + model + '.json', model_name:model, context:32768, ready:true});
    writeFileSync(path, JSON.stringify({
      model, arch, exe:'component:strata-' + (arch === 'deepseek41' ? 'dsv41' : 'glimmer'),
      [fileKey]:vision, [draftKey]:draft, args:['--model', main, draftFlag, draft, '--mmproj', vision],
    }));
    const state = await f.control.refresh(true);
    assert.equal(state.installed.models.find(item => item.model === model).visionPrepared, true);
    const base = f.control.settings(model).values;
    const values = {...base, [engine.effort]:'low', ling_mtp:'off'};
    f.control.save(model, {base, values});
    assert.equal(f.control.settings(model).values[engine.effort], 'low');
    const job = await finishJob(f.control, f.control.operation('load', {model, vision:'no'}).id);
    assert.equal(job.state, 'done', job.error);
    const instance = f.control.resolveInstance(job.result.instanceId);
    assert.equal(instance.arch, arch);
    assert.equal(instance.vision, false);
    const launch = JSON.parse(readFileSync(instance.configPath, 'utf8'));
    assert.equal(launch.args.includes(draft), false);
    assert.equal(launch.args.includes(vision), false);
    assert.equal(JSON.parse(readFileSync(path, 'utf8'))[fileKey], vision);
    assert.equal(f.rpcCalls.some(call => call.name === 'strata_install'), false);
  });

  test(arch + ' companion-only files invalidate a reviewed launch on older Control versions', t => {
    const dir = mkdtempSync(join(tmpdir(), 'strata-companion-'));
    t.after(() => rmSync(dir, {recursive:true, force:true}));
    const file = join(dir, 'vision.gguf');
    writeFileSync(file, 'original');
    const config = {arch, args: [], [fileKey]: file};
    const record = launchRecord({entry:{model:arch, ready:true}, native:true, raw:JSON.stringify(config), config});
    assert.equal(unchanged(record), true);
    rmSync(file);
    assert.equal(unchanged(record), false);
  });
}

test('standalone settings and device eligibility remain specific to each family', () => {
  assert.deepEqual(validateNativeSettings({parallel:64}, {arch:'muse-glimmer'}), {parallel:64});
  assert.throws(() => validateNativeSettings({parallel:64}, {arch:'deepseek41'}));
  assert.deepEqual(validateNativeSettings({drafting:'dfly2.1'}, {arch:'hy4-flash'}), {drafting:'dfly2.1'});
  assert.throws(() => validateNativeSettings({drafting:'dfly2.1'}, {arch:'muse-glimmer'}));
  const mac = {engine_vendor:'apple', gpus:[{vendor:'apple', index:0, vram_gb:96}]};
  assert.equal(backendReason(mac, 'hy4-flash', 'IQ2_AH', {format:'gguf'}), null);
  assert.match(backendReason(mac, 'hy4-flash', 'Q4_K_M_MTP_Q8_0', {format:'gguf'}), /NVIDIA/);
  assert.equal(backendReason(mac, 'deepseek41', 'GSQ-RCO-IQ1_S', {dsv41:{shipped:false,backend_words:'Unavailable'}}), 'Unavailable');
});
