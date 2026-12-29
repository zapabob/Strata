"""Offline comparison of the installed vision-capable Glimmer binary and the merged build."""
import argparse
import json
import os
from pathlib import Path
import statistics
import subprocess
import threading
import time

from muse_throughput import HASH, load_inputs, nvml_meter, require, sha, write_json


def first_diff(a, b):
    return next((i for i in range(max(len(a), len(b))) if a[i:i+1] != b[i:i+1]), None)


def execute(args):
    cases = load_inputs(args)
    # Explicitly separate synthetic next-period copying from language prompts.
    motif = cases['en'][0][42:46]
    require(all(0 <= x < 200000 for x in motif), "invalid period")
    cases['period'] = [motif * 20, 64]
    chosen = args.cases.split(',')
    require(len(set(chosen)) == len(chosen) and set(chosen) <= cases.keys(), "cases")
    dest = args.out / args.tag
    dest.mkdir(exist_ok=False)
    jobs = [dict(id='warm', prompt_ids=cases['ja'][0], gen=9, tf=0)]
    for trial in range(args.trials):
        for name in (chosen if trial % 2 == 0 else reversed(chosen)):
            ids, n = cases[name]
            jobs.append(dict(id=f'{name}-{trial+1}', prompt_ids=ids, gen=n, tf=0))
    batch = dest / 'jobs.jsonl'
    batch.write_text(''.join(json.dumps(j) + '\n' for j in jobs), encoding='ascii')
    cmd = [str(args.exe), '--model', str(args.model), '--ctx', str(args.ctx), '--gpus', '2',
           '--parallel', '1', '--kv', 'auto', '--mmproj', str(args.mmproj), '--vision-mode', 'cpu',
           '--jobs', str(batch), '--jobs-out', str(dest)]
    if args.mode != 'base':
        cmd.extend(['--glimmer-lookahead', args.mode])
    env = {k: v for k, v in os.environ.items() if not k.startswith(('STRATA_', 'GLIMMER_'))}
    names, meters = zip(*(nvml_meter(i) for i in range(2)))
    done = threading.Event()
    peak = [read() for read in meters]
    report = dict(cmd=cmd, model_sha=HASH, exe_sha=sha(args.exe), inputs_sha=sha(batch),
                  mmproj_size=args.mmproj.stat().st_size, gpus=names, before_bytes=peak.copy(),
                  nvml_interval_ms=10, mode=args.mode, trials=args.trials, method="greedy, no prefix reuse")
    write_json(dest / 'run.json', report)
    def track():
        while not done.wait(.01):
            for i, read in enumerate(meters):
                peak[i] = max(peak[i], read())
    monitor = threading.Thread(target=track, daemon=True)
    monitor.start()
    start = time.monotonic()
    try:
        with (dest / 'native.log').open('wb') as log:
            r = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, env=env, timeout=1800)
            report['exit'] = r.returncode
            r.check_returncode()
    finally:
        done.set()
        monitor.join()
        report.update(peak_board_bytes=peak, seconds=time.monotonic() - start)
        write_json(dest / 'run.json', report)
    summary = {}
    for name in chosen:
        rows = [json.loads((dest / f'{name}-{t+1}.gen.json').read_text()) for t in range(args.trials)]
        require(all(not row['nan'] and 0 < len(row['gen_ids']) <= cases[name][1] and
                    all(0 <= tok < 202048 for tok in row['gen_ids']) and row['decode_tok_s'] > 0
                    and row['pp_tok_s'] > 0 for row in rows), name)
        reference = (json.loads((args.out / args.compare / f'{name}-1.gen.json').read_text())
                     if args.compare else rows[0])
        stats = dict(prompt=len(cases[name][0]), tokens=[len(r['gen_ids']) for r in rows],
                     ends=[r['gen_ids'][-1] for r in rows],
                     first_diff=[first_diff(reference['gen_ids'], r['gen_ids']) for r in rows],
                     self_diff=[first_diff(rows[0]['gen_ids'], r['gen_ids']) for r in rows])
        for key in ('pp_tok_s', 'decode_tok_s', 'drafts_offered', 'drafts_accepted', 'muse_rounds',
                    'muse_accepted', 'muse_offered', 'suffix_prewarmed'):
            if key in rows[0]:
                samples = [r[key] for r in rows]
                stats[key] = [min(samples), statistics.median(samples), max(samples)]
        summary[name] = stats
        print(name, stats['tokens'], stats['pp_tok_s'][1], stats['decode_tok_s'][1],
              stats.get('muse_accepted'), stats['first_diff'], flush=True)
    write_json(dest / 'summary.json', dict(reference=args.compare, cases=summary))


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    for key in ('model', 'exe', 'mmproj', 'out'):
        p.add_argument(key, type=Path)
    p.add_argument('tag')
    p.add_argument('--mode', choices=('base', 'auto', 'standard', 'muse', 'off'), default='base')
    p.add_argument('--compare')
    p.add_argument('--cases', default='ja,en,code,table,copy,period,edge,cold')
    p.add_argument('--trials', type=int, default=3)
    p.add_argument('--ctx', type=int, default=262144)
    execute(p.parse_args())
