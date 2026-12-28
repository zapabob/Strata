"""Reconcile every ID/stop and aggregate independent replay runs, keeping denominators separate."""
import json
import sys
from pathlib import Path
from statistics import median


def ensure(ok, key):
    if not ok:
        raise ValueError(f'unverified run: {key}')


def divide(n, d):
    return n / d if d else None


def stats(rows, k):
    xs = [row[k] for row in rows]
    return [min(xs), median(xs), max(xs)]


def collect(root):
    reports = {}
    gold = {}
    for prefix in ['fresh0', 'fresh1', 'previous0', 'previous1']:
        manifest = json.loads((root / (prefix+'.manifest.json')).read_text())
        data = [json.loads(line) for line in (root / (prefix+'.jsonl')).read_text().splitlines()]
        group = {}
        for row in data:
            key = (row['lang'], row['mode'])
            ensure(row['first_diff'] is None and row['gpu'] == manifest['gpu'], key)
            group.setdefault(key, []).append(row)
            ids = [(r['prompt'], r['ids'], r['stop']) for r in row['rows']]
            golden = gold.setdefault((manifest['split'], row['lang']), ids)
            ensure(ids == golden, f'ID/length/stop {prefix} {key}')
        result = {}
        for lang in (['ja', 'en'] if prefix.startswith('fresh') else ['ja', 'en', 'code']):
            result[lang] = {}
            for mode in manifest['order']:
                runs = group[(lang, mode)]
                ensure(sorted(r['trial'] for r in runs) == list(range(1, manifest['trials']+1)), mode)
                r = runs[0]
                fields = ('hits offered bonus ahead reused reused_hits covered rounds steps h2d d2h '
                          'device_peak workspace log_peak calls terminal_hits').split()
                ensure(all(len({run[k] for run in runs}) == 1 for k in fields), (prefix, lang, mode))
                counters = {k: r[k] for k in fields}
                result[lang][mode] = dict(**counters, prompts=len(r['rows']),
                    generated=sum(len(q['ids']) for q in r['rows']), stops=sum(q['stop']=='stop' for q in r['rows']),
                    acceptance=divide(r['hits'], r['offered']), coverage=divide(r['covered'], r['rounds']),
                    steps_per_round=divide(r['steps'], r['rounds']),
                    emitted_per_round=divide(sum(max(0,len(q['ids'])-1) for q in r['rows']), r['rounds']),
                    **{k: stats(runs, k) for k in ('pp_tps', 'dec_tps', 'board_before', 'board_peak')})
            for mode, row in result[lang].items():
                row['relative_decode'] = {m: row['dec_tps'][1]/base['dec_tps'][1] for m, base in result[lang].items()}
                if prefix.startswith('fresh'):
                    print(prefix,lang,mode, *(round(row[k][1],1) for k in ['pp_tps','dec_tps']),
                          row['hits'], row['offered'], row['reused'], row['covered'], row['rounds'])
        ensure(len(data) == len(result) * manifest['trials'] * len(manifest['order']), prefix)
        reports[prefix] = dict(manifest=manifest, cases=result, mismatches=0)
    (root / 'summary.json').write_text(json.dumps(reports, indent=2)+'\n')


if __name__ == '__main__':
    collect(Path(sys.argv[1]))
