import { tr } from '../lib/i18n';
/** The benchmark results' screen: every measurement JSON the host found, the paired
 *  statistics when two files form an OFF/ON pair, and a way to export what is shown. */
import { useCallback, useEffect, useMemo, useState } from 'react';
import { Btn, Empty, ErrorNotice, Icon, IconBtn, Select } from '../components/ui';
import { Screen } from '../components/layout';
import { api } from '../lib/client';

interface BenchFile {
    name: string;
    bytes: number;
    modified: string;
    summary: { kind?: string; count?: number; retrieved?: number; keys?: string[] };
}
interface BenchList {
    dir: string;
    files: BenchFile[];
}
/** One paired comparison the host computed (all numbers already rounded there). */
interface PairedStats {
    pairs: number;
    seconds?: { off_mean: number; on_mean: number; mean_diff: number; sd_diff: number;
        cohens_dz: number | null; ci95: [number, number] | null; n: number };
    retrieval: { off_hits: number; on_hits: number; pairs: number };
}
interface RoundRow {
    side?: string; round?: number; task?: string; metric?: string;
    value?: number; seconds?: number; hit?: boolean; retrieved?: boolean;
}

const pct = (hits: number, total: number) => total ? `${Math.round(100 * hits / total)}%` : '—';
const secs = (v: number | null | undefined) => v == null ? '—' : `${v.toFixed(2)}s`;

export function BenchmarksScreen() {
    const [list, setList] = useState<BenchList | null>(null);
    const [error, setError] = useState('');
    const [selected, setSelected] = useState('');
    const [detail, setDetail] = useState<unknown>(null);
    const [stats, setStats] = useState<PairedStats | null>(null);
    const [pairWith, setPairWith] = useState('');
    const [loading, setLoading] = useState(false);

    const load = useCallback(async () => {
        setLoading(true);
        setError('');
        try {
            const l = await api.get<BenchList>('/api/benchmarks');
            setList(l);
            setSelected(cur => cur || l.files[0]?.name || '');
        } catch (e) { setError(e instanceof Error ? e.message : String(e)); }
        finally { setLoading(false); }
    }, []);

    useEffect(() => { load(); }, [load]);

    // The selected file's content; and when a comparison file is picked, the paired stats too.
    useEffect(() => {
        if (!selected) { setDetail(null); setStats(null); return; }
        let live = true;
        (async () => {
            setError('');
            try {
                const d = await api.get<unknown>(`/api/benchmarks/file/${encodeURIComponent(selected)}`);
                if (!live) return;
                setDetail(d);
                if (pairWith) {
                    const q = `${encodeURIComponent(selected)}..${encodeURIComponent(pairWith)}`;
                    const s = await api.get<PairedStats>(`/api/benchmarks/pair/${q}`);
                    if (live) setStats(s);
                } else setStats(null);
            } catch (e) { if (live) setError(e instanceof Error ? e.message : String(e)); }
        })();
        return () => { live = false; };
    }, [selected, pairWith]);

    const files = list?.files ?? [];
    const otherFiles = useMemo(() => files.filter(f => f.name !== selected), [files, selected]);
    const rows: RoundRow[] = useMemo(() => Array.isArray(detail) ? detail as RoundRow[] : [], [detail]);

    /** Export what is shown: the raw JSON (as stored) or the visible table as CSV. */
    function exportJson() {
        if (detail == null) return;
        const blob = new Blob([JSON.stringify(detail, null, 1)], { type: 'application/json' });
        const a = document.createElement('a');
        a.href = URL.createObjectURL(blob);
        a.download = selected || 'benchmarks.json';
        a.click();
        URL.revokeObjectURL(a.href);
    }
    function exportCsv() {
        const header = ['side', 'round', 'task', 'seconds', 'hit'];
        const lines = [header.join(',')];
        for (const r of rows)
            lines.push([r.side ?? '', r.round ?? '', r.task ?? '', r.seconds ?? r.value ?? '', r.hit ?? r.retrieved ?? ''].join(','));
        if (stats?.seconds)
            lines.push(`PAIRED,${stats.seconds.n},all,off=${stats.seconds.off_mean};on=${stats.seconds.on_mean};dz=${stats.seconds.cohens_dz ?? ''}`);
        const blob = new Blob([lines.join('\n')], { type: 'text/csv' });
        const a = document.createElement('a');
        a.href = URL.createObjectURL(blob);
        a.download = (selected || 'benchmarks').replace(/\.json$/, '') + '.csv';
        a.click();
        URL.revokeObjectURL(a.href);
    }

    return <Screen title={tr('Benchmarks')} sub={list ? tr('Results from {0}', [list.dir]) : tr('The saved benchmark measurements, as JSON')}
        actions={<>
            <IconBtn name="refresh" title={tr('Reload')} onClick={load}/>
            <Btn onClick={exportJson} disabled={detail == null}>{tr('Export JSON')}</Btn>
            <Btn onClick={exportCsv} disabled={!rows.length}>{tr('Export CSV')}</Btn>
        </>}>
        {error ? <ErrorNotice message={error}/> : null}
        {!loading && !files.length && !error
            ? <Empty icon="gauge" title={tr('No benchmark results yet')} body={tr('Measurement JSON files saved under the models folder bench-results directory show up here.')}/>
            : null}
        <div className="stack">
            <div className="row" style={{ gap: 12, alignItems: 'end', flexWrap: 'wrap' }}>
                <label className="col" style={{ gap: 4 }}>
                    <span className="xs muted">{tr('Result file')}</span>
                    <Select value={selected} onChange={setSelected} ariaLabel={tr('Result file')}
                        options={files.map(f => ({ value: f.name, label: `${f.name} (${f.summary.count ?? f.summary.kind ?? '?'}${f.summary.retrieved != null ? `, ${f.summary.retrieved}/${f.summary.count} found` : ''})` }))}/>
                </label>
                <label className="col" style={{ gap: 4 }}>
                    <span className="xs muted">{tr('Compare with (optional)')}</span>
                    <Select value={pairWith} onChange={setPairWith} ariaLabel={tr('Compare with (optional)')}
                        options={[{ value: '', label: tr('— none —') }, ...otherFiles.map(f => ({ value: f.name, label: f.name }))]} />
                </label>
            </div>
            {stats ? <section className="st-card" aria-label={tr('Paired statistics')}>
                <div className="st-metric__label"><Icon name="gauge" size={18}/>{tr('Paired statistics')}<span className="monitor-metric__sub">{tr('{0} matched pairs', [String(stats.pairs)])}</span></div>
                <table className="st-table" style={{ marginTop: 8 }}>
                    <thead><tr><th>{tr('Metric')}</th><th>{tr('OFF')}</th><th>{tr('ON')}</th><th>{tr('Mean diff')}</th><th>{tr("Cohen's dz")}</th><th>{tr('95% CI')}</th></tr></thead>
                    <tbody>
                        {stats.seconds ? <tr>
                            <td>{tr('Seconds per request')}</td>
                            <td>{secs(stats.seconds.off_mean)}</td>
                            <td>{secs(stats.seconds.on_mean)}</td>
                            <td>{secs(stats.seconds.mean_diff)}</td>
                            <td>{stats.seconds.cohens_dz ?? '—'}</td>
                            <td>{stats.seconds.ci95 ? `[${stats.seconds.ci95[0]}, ${stats.seconds.ci95[1]}]` : '—'}</td>
                        </tr> : null}
                        <tr>
                            <td>{tr('Retrieval hits')}</td>
                            <td>{stats.retrieval.off_hits}/{stats.retrieval.pairs} ({pct(stats.retrieval.off_hits, stats.retrieval.pairs)})</td>
                            <td>{stats.retrieval.on_hits}/{stats.retrieval.pairs} ({pct(stats.retrieval.on_hits, stats.retrieval.pairs)})</td>
                            <td>—</td><td>—</td><td>—</td>
                        </tr>
                    </tbody>
                </table>
            </section> : null}
            {rows.length ? <section className="st-card" aria-label={tr('Rounds')}>
                <div className="st-metric__label"><Icon name="activity" size={18}/>{tr('Rounds')}<span className="monitor-metric__sub">{tr('{0} rows', [String(rows.length)])}</span></div>
                <table className="st-table" style={{ marginTop: 8 }}>
                    <thead><tr><th>{tr('Side')}</th><th>{tr('Round')}</th><th>{tr('Task')}</th><th>{tr('Seconds')}</th><th>{tr('Hit')}</th></tr></thead>
                    <tbody>
                        {rows.map((r, i) => <tr key={i}>
                            <td>{r.side ?? '—'}</td>
                            <td>{r.round ?? '—'}</td>
                            <td>{r.task ?? '—'}</td>
                            <td>{secs(r.seconds ?? r.value)}</td>
                            <td>{(r.hit ?? r.retrieved) ? <Icon name="check" size={14}/> : '—'}</td>
                        </tr>)}
                    </tbody>
                </table>
            </section> : null}
            {detail != null && !rows.length ? <section className="st-card">
                <div className="st-metric__label"><Icon name="file" size={18}/>{selected}</div>
                <pre className="xs muted" style={{ whiteSpace: 'pre-wrap', marginTop: 8 }}>{JSON.stringify(detail, null, 1).slice(0, 4000)}</pre>
            </section> : null}
        </div>
    </Screen>;
}
