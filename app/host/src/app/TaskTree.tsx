import { Suspense, useRef, useState } from 'react';
import { tr } from '../lib/i18n';
import { Btn, Dialog, Icon, IconBtn } from '../components/ui';
import { api } from '../lib/client';
import { navigate, href, useLocation } from '../lib/router';
import { blankTask, taskPath, taskReviewCurrent, type Task } from '../lib/tasks';
import { boardSource, refreshTasks } from '../lib/board-source';
import { useTaskSnapshot } from '../lib/use-board';
import { lazyScreen } from '../lib/lazy-screen';
import { SettingsDraftBoundary } from '../lib/settings-drafts';
import { useNative } from '../lib/native';
import { chatInstance, instanceReady } from '../lib/no-model';
import { pushToast, setNavOpen, useStore } from '../lib/store';

const TaskEditor = lazyScreen(() => import('../components/TaskEditor'), module => module.TaskEditor);

/** Reuse the board feed, so the sidebar and task manager see the same version and run. */
export function TaskTree({ collapsed, need }: { collapsed: boolean; need: number }) {
    const location = useLocation();
    const shared = useTaskSnapshot();
    const tasks = shared.tasks.filter((t): t is Task & { id: string } => !!t.id && !t.archived);
    const [editor, setEditor] = useState<Task | null>(null);
    const [remove, setRemove] = useState<Task | null>(null);
    const [error, setError] = useState('');
    const [busy, setBusy] = useState(false);
    const saving = useRef(false);
    const [storedOpen, setStoredOpen] = useState<string | null>(() => {
        try { return localStorage.getItem('strata.tasks-open'); } catch { return null; }
    });
    const open = storedOpen === null ? tasks.length > 0 : storedOpen === 'true';
    const nativeReady = useNative(n => {
        if (!n?.instances.length) return null;
        const current = chatInstance(n);
        return !!current && instanceReady(current);
    });
    const loaded = useStore(s => s.library?.variants.some(v => v.id === s.library?.loaded));
    const stale = !!remove && (!!shared.error || !taskReviewCurrent(remove, tasks.find(t => t.id === remove.id)));

    async function deleteTask() {
        if (!remove?.id || saving.current || remove.status === 'running') return;
        const current = boardSource.getSnapshot();
        if (current.error || !taskReviewCurrent(remove, current.tasks.find(t => t.id === remove.id))) return;
        saving.current = true;
        setBusy(true);
        setError('');
        try {
            await api.del(taskPath(remove, 'update'));
            setRemove(null);
            if (location.route === 'tasks' && location.param === remove.id) navigate('tasks');
            pushToast('success', 'Task removed', remove.title);
        } catch (e) {
            setError(e instanceof Error ? e.message : String(e));
        } finally {
            await refreshTasks();
            saving.current = false;
            setBusy(false);
        }
    }
    function toggle() {
        const value = String(!open);
        setStoredOpen(value);
        try { localStorage.setItem('strata.tasks-open', value); } catch { /* Retain this window's choice. */ }
    }

    return <>
        {!collapsed && <section className="task-tree" aria-label={tr("Scheduled tasks")}>
            <div className="ws__head">
                <button className="navgroup__label task-tree__heading" aria-expanded={open} onClick={toggle}>
                    {tr("Tasks")}
                    {need > 0 && <span className="navcount" aria-label={tr("{0} need your attention", [need])}>{need}</span>}
                    <Icon name="chevron" size={12} className={open ? 'ws__chev is-open' : 'ws__chev'}/>
                </button>
                <IconBtn name="plus" title={tr("New task")} onClick={() => { setNavOpen(false); setEditor(blankTask()); }}/>
            </div>
            {open && <div className="navsessions">
                <a className="navsession" href="#/tasks?view=schedule" onClick={() => setNavOpen(false)}>
                    <Icon name="clock" size={15}/><span className="navsession__title">{tr("Scheduled tasks")}</span>
                </a>
                <a className="navsession" href={href('tasks')} onClick={() => setNavOpen(false)}>
                    <Icon name="panel" size={15}/><span className="navsession__title">{tr("Task board")}</span>
                </a>
                {tasks.map(t => <div className="ws__session task-tree-row" key={t.id}>
                    <a className="navsession" href={href('tasks', t.id)} onClick={() => setNavOpen(false)}
                        aria-current={location.route === 'tasks' && location.param === t.id ? 'page' : undefined} title={t.title}>
                        <span className="navsession__title">{t.title}</span>
                        {t.status === 'error' && <span className="navsession__dot navsession__dot--warn" role="img" aria-label={tr("Needs attention")}/>}
                        {!t.enabled && <Icon name="clock" size={12}/>}
                    </a>
                    <div className="task-tree-actions">
                        <IconBtn name="pencil" title={tr("Edit task {0}", [t.title])} disabled={busy || !!shared.error || t.status === 'running'}
                            onClick={() => { setNavOpen(false); setEditor({ ...t }); }}/>
                        <IconBtn name="trash" title={tr("Delete task {0}", [t.title])} disabled={busy || !!shared.error || t.status === 'running'}
                            onClick={() => { setNavOpen(false); setError(''); setRemove(t); }}/>
                    </div>
                </div>)}
                {!tasks.length && shared.ready && !shared.error && <p className="small muted ws__empty">{tr("No tasks yet")}</p>}
                {shared.error && <p className="xs inline-error">{tr("Couldn’t load tasks.")}</p>}
            </div>}
        </section>}
        {editor && <SettingsDraftBoundary><Suspense fallback={<p role="status">{tr('Loading…')}</p>}>
            <TaskEditor task={editor} onClose={() => setEditor(null)} canRun={nativeReady ?? !!loaded}
                onSaved={() => { setEditor(null); void refreshTasks(); }}/>
        </Suspense></SettingsDraftBoundary>}
        <Dialog open={!!remove} compact title={tr(stale ? 'Task unavailable' : 'Remove this task?')} onClose={() => !busy && setRemove(null)}
            actions={<>
                <Btn disabled={busy} onClick={() => setRemove(null)}>{tr('Keep task')}</Btn>
                <Btn variant="danger" disabled={busy || stale} onClick={() => void deleteTask()}>{tr(busy ? 'Removing…' : 'Remove task')}</Btn>
            </>}>
            <p><strong>{remove?.title}</strong>{tr(' will stop running and be removed.')}</p>
            {error && <p role="alert">{tr(error)}</p>}
        </Dialog>
    </>;
}
