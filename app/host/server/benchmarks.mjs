/**
 * benchmarks.mjs - the benchmark results' registry for the desktop UI.
 *
 * The results live as JSON files in a results directory (the models dir's
 * `bench-results` subfolder by default; STRATA_BENCH_DIR overrides).  Each file is one
 * measurement (the needle rounds, the RULER parts, the paired statistics) and is served
 * as-is so the UI can render the tables and the statistics without the host knowing
 * their schemas.
 */
import { existsSync, readFileSync, readdirSync, statSync } from 'node:fs';
import { join } from 'node:path';
/** Parse JSON that may carry a UTF-8 BOM (files written by PowerShell tooling). */
function parseJsonLoose(text) {
  return JSON.parse(text.charCodeAt(0) === 0xfeff ? text.slice(1) : text);
}

export function benchDir(modelsDir, env = process.env) {
  if (env.STRATA_BENCH_DIR) return env.STRATA_BENCH_DIR;
  return join(modelsDir ?? '.', 'bench-results');
}

/** List the result files: the name, the modified time, the size, and a light summary. */
export function listBenchmarks(modelsDir, env = process.env) {
  const dir = benchDir(modelsDir, env);
  if (!existsSync(dir)) return { dir, files: [] };
  const files = readdirSync(dir)
    .filter(name => name.endsWith('.json') && !name.endsWith('.bak'))
    .sort((a, b) => a.localeCompare(b))
    .map(name => {
      const path = join(dir, name);
      const st = statSync(path);
      let summary = {};
      try {
        const parsed = parseJsonLoose(readFileSync(path, 'utf8'));
        if (Array.isArray(parsed)) {
          summary = { kind: 'rounds', count: parsed.length, retrieved: parsed.filter(r => r.retrieved).length };
        } else if (parsed && typeof parsed === 'object') {
          summary = { kind: 'object', keys: Object.keys(parsed).slice(0, 8) };
        }
      } catch { summary = { kind: 'unreadable' }; }
      return { name, bytes: st.size, modified: st.mtime.toISOString(), summary };
    });
  return { dir, files };
}

/** One result file's full content (the JSON as-is, the schema untouched). */
export function readBenchmark(modelsDir, name, env = process.env) {
  if (!/^[\w.-]+\.json$/.test(name)) throw new Error('invalid benchmark name');
  const path = join(benchDir(modelsDir, env), name);
  if (!existsSync(path)) throw new Error(`benchmark not found: ${name}`);
  return parseJsonLoose(readFileSync(path, 'utf8'));
}

/** The paired statistics for one result pair (the OFF and the ON files): the paired
 *  t-test, Cohen's dz, the 95% CI.  Computed in-process so the UI can show the stats
 *  without shelling out.  The retrieval rate is tallied separately. */
export function pairedStats(modelsDir, offName, onName, env = process.env) {
  const off = readBenchmark(modelsDir, offName, env);
  const on = readBenchmark(modelsDir, onName, env);
  if (!Array.isArray(off) || !Array.isArray(on)) throw new Error('paired stats need round-array results');
  const key = r => `${r.round}:${r.task ?? r.needle ?? ''}`;
  const onByKey = Object.fromEntries(on.map(r => [key(r), r]));
  const pairs = off.filter(r => onByKey[key(r)]).map(r => ({ off: r, on: onByKey[key(r)] }));
  const secsOff = pairs.map(p => p.off.seconds ?? p.off.value ?? null).filter(v => v != null);
  const secsOn = pairs.map(p => p.on.seconds ?? p.on.value ?? null).filter(v => v != null);
  const mean = a => a.reduce((x, y) => x + y, 0) / (a.length || 1);
  const round2 = v => Math.round(v * 100) / 100;
  const out = { pairs: pairs.length };
  if (secsOff.length && secsOn.length && secsOff.length === secsOn.length) {
    const diffs = secsOff.map((v, i) => v - secsOn[i]);
    const md = mean(diffs);
    const sd = Math.sqrt(mean(diffs.map(d => (d - md) ** 2)));
    const n = diffs.length;
    const se = n > 1 ? sd / Math.sqrt(n) : 0;
    const tcrit = n > 1 ? tQuantile975(n - 1) : 0;
    out.seconds = {
      off_mean: round2(mean(secsOff)), on_mean: round2(mean(secsOn)),
      mean_diff: round2(md), sd_diff: round2(sd),
      cohens_dz: sd ? round2(md / sd) : null,
      ci95: n > 1 ? [round2(md - tcrit * se), round2(md + tcrit * se)] : null,
      n,
    };
  }
  const hitsOff = pairs.filter(p => p.off.retrieved || p.off.hit).length;
  const hitsOn = pairs.filter(p => p.on.retrieved || p.on.hit).length;
  out.retrieval = { off_hits: hitsOff, on_hits: hitsOn, pairs: pairs.length };
  return out;
}

/** The two-sided 97.5th percentile of the t distribution - the small-n table. */
function tQuantile975(df) {
  const table = { 1: 12.706, 2: 4.303, 3: 3.182, 4: 2.776, 5: 2.571, 6: 2.447, 7: 2.365,
    8: 2.306, 9: 2.262, 10: 2.228, 12: 2.179, 15: 2.131, 20: 2.086, 25: 2.060, 30: 2.042 };
  if (table[df]) return table[df];
  if (df > 30) return 1.96;
  const keys = Object.keys(table).map(Number).sort((a, b) => a - b);
  const lo = Math.max(...keys.filter(k => k <= df));
  const hi = Math.min(...keys.filter(k => k >= df));
  return table[lo] + (table[hi] - table[lo]) * ((df - lo) / (hi - lo));
}
