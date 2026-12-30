import { museControl, useMuseChat, phaseName, useMuseRun, museLabel, museText } from '../lib/muse-run';
import { projectedModelState } from '../lib/native-monitor';
import { TaskTree } from './TaskTree';
import { WorkspaceFiles, type WorkspaceFileCommand } from './WorkspaceFiles';
import { HakuaLlamaChat, type LlamaMemoryAccess } from '../components/HakuaLlamaChat';
import { api } from '../lib/client';
import { useCopy } from '../lib/use-copy';
import { draftText, observeDrafts } from '../lib/draft-index';
import { draftFiles, useDraftFiles } from '../lib/draft-files';
import { pendingChatPhotos, useChatPhotos } from '../lib/chat-photos';
import { focusNavigation } from './ChatNavigation';
import { searchLibrary } from '../lib/chat-sync';
import {sessionTitle} from '../lib/session-title';
import { tr } from '../lib/i18n';
import { nativeState, useNative } from '../lib/native';
import { modelFamilyIcon } from '../lib/model-icons';
import { chosenRemote, remoteReadiness, sidebarModel, type SidebarModel } from '../lib/composer-model';
import { chatInstance, noModelNotice } from '../lib/no-model';
import { useBoardNeed } from '../lib/use-board';
/** Quiet navigation, with the same destinations at every window size. */
import { memo, useSyncExternalStore, useEffect, useId, useLayoutEffect, useMemo, useRef, useState, type RefObject } from 'react';
import { FloatingMenu } from '../components/FloatingMenu';
import { measureFrame } from '../lib/overlay-place';
import { QuitStrataDialog } from '../components/QuitStrata';
import { openUpdateReview } from '../lib/start-update';
import { useStrataUpdateWaiting } from '../lib/update-check';
import { useAppMode } from '../lib/app-mode';
import { href, useLocation, type Route } from '../lib/router';
import { cx, relTime, relTimeShort } from '../lib/format';
import { useMedia } from '../lib/responsive';
import { openChatHistory, historyEvent, historyMatches, setHistoryJump, type ChatFilter, type HistoryMatch, type HistoryView } from '../lib/chat-history';
import { useImeKeys } from '../lib/ime-keys';
import type { Session } from '../lib/types';
import { runCommand } from '../lib/commands';
import { focusChatComposer } from '../lib/composer-focus';
import { useBindings } from '../lib/shortcut-bindings';
import { useListWindow } from '../components/ListTools';
import { Btn, Dialog, Icon, IconBtn, Select, Empty, type IconName } from '../components/ui';
import { workspaceIdForSession } from '../lib/session-workspace';
import { Brand } from '../components/Brand';
import { SidebarUpdateCard } from '../components/SidebarUpdateCard';
import { DownloadsDock } from '../components/DownloadsPanel';
import { ChatVersions } from '../components/ChatVersions';
import { deleteSelectedSessions, deleteWorkspaceSessions, pushToast, setTheme, retryChatHistory, reviewChat, addWorkspace, deleteDamagedChat, deleteSession, go, isUnread, liveChatIds, moveSession, pickWorkspace, renameSession, removeWorkspace, renameWorkspace, selectSession, setActiveWorkspace, setNavOpen, setSettingsSection, togglePin, toggleArchive, changeTrash, ensureFullChat, flushSessions, TRASH_RETENTION_MS, useStore } from '../lib/store';
const DraftMark = memo(function DraftMark({ id }: { id: string }) {
    useStore(s => s.language);
    const typing = useSyncExternalStore(observeDrafts, () => !!draftText(id));
    const { files } = useDraftFiles(id);
    const photos = useChatPhotos(id);
    return typing || files.length || photos.length ?
        <span className="navsession__draft" role="img" aria-label={tr('Unsent draft')} title={tr('Unsent draft')}><Icon name="pencil" size={13}/></span> : null;
});

function hasDraft(id: string) {
    return !!(draftText(id) || draftFiles(id).files.length || pendingChatPhotos(id).length);
}

export function Sidebar({ containerRef }: {
    containerRef: RefObject<HTMLElement | null>;
}) {
    useBindings();
    const location = useLocation();
    const boardNeed = useBoardNeed();
    const compact = useMedia('(max-width: 1279px)');
    const desktopHidden = useStore(s => s.rail);
    const navOpen = useStore(s => s.navOpen);
    const collapsed = compact ? !navOpen : desktopHidden;
    const spaciousNav = useMedia('(min-height: 760px)');
    const historyLoading = useStore(s => s.historyLoading);
    const failedCount = useStore(s => s.historyFailures.length);
    const offline = useStore(s => s.historyOffline);
    const versions = useStore(s => s.chatVersions);
    const review = useStore(s => s.reviewChatId);
    const questions = useStore(s => s.agentAsks);
    const attention = (chat: Session) => questions[chat.id]?.length ? 'Needs your answer' :
        chat.messages.at(-1)?.tools?.some(t => t.state === 'proposed') ? 'Needs approval' : '';
    const [recentOpen, setRecentOpen] = useState(false);
    const { copied: memoryKeyCopied, copy: copyMemoryKey } = useCopy();
    const [hakuaAccess, setHakuaAccess] = useState<{profileKey: string; profileRoot?: string} | null>(null);
    const [llamaAccess,setLlamaAccess]=useState<LlamaMemoryAccess|null>(null);
    const [hakuaOpening,setHakuaOpening]=useState(false);
    const [workspaceMenu, setWorkspaceMenu] = useState<{ id: string; anchor: HTMLElement } | null>(null);
    const [fileCommands, setFileCommands] = useState<Record<string, WorkspaceFileCommand>>({});
    const [workspaceBusy, setWorkspaceBusy] = useState(false);
    const [clearChats, setClearChats] = useState<{ workspaceId: string; ids: string[] } | null>(null);
    const [historyView, setHistoryView] = useState<HistoryView | null>(null);
    const sessions = useStore(s => collapsed && !recentOpen && !clearChats ? null : s.sessions) ?? [];
    useEffect(() => {
        const show = (event: Event) => {
            setHistoryView((event as CustomEvent<HistoryView>).detail);
            setNavOpen(false); setRecentOpen(true);
        };
        window.addEventListener(historyEvent, show);
        return () => window.removeEventListener(historyEvent, show);
    }, []);
    function closeSearch() {
        setRecentOpen(false);
        setHistoryView(null);
        // An overlay trigger may have disappeared while opening history.
        requestAnimationFrame(() => {
            if (document.activeElement === document.body)
                document.querySelector<HTMLElement>('.nav:not([inert]) .nav-search-open, .sidebar-opener button, .chat-history-trigger')?.focus({preventScroll:true});
        });
    }
    // Chat files the host has a name for but cannot read: listed at the foot of the chat list so one can be deleted (#5421).
    const damaged = useStore(s => s.damagedChats), newer = useStore(s => s.newerChats);
    const library = useStore(s => s.library);
    const monitorPhase = useStore(s => s.monitor?.phase ?? 'idle');
    const phaseLabel = useStore(s => s.monitor?.phaseLabel ?? '');
    const workspaces = useStore(s => s.workspaces);
    const activeWorkspace = useStore(s => s.activeWorkspace);
    const activeSession = useStore(s => s.activeSession);
    const focusChat = useRef<string | null>(null);
    useEffect(() => {
        const id = focusChat.current;
        if (!id || navOpen) return;
        if (location.route !== 'chat' || location.param !== id) { focusChat.current = null; return; }
        if (activeSession !== id) return;
        focusChat.current = null;
        // The overlay releases inert and restores its opener in the parent's
        // close effect. Only an explicit selection should move on to writing.
        queueMicrotask(() => {
            const active = document.activeElement;
            if (document.hidden || (active !== document.body && !active?.closest('.sidebar-opener, .nav'))) return;
            const target = document.querySelector<HTMLElement>('.main .askq__own:not(:disabled), .main textarea[data-chat-owner]:not(:disabled)');
            if (target && (!target.dataset.chatOwner || target.dataset.chatOwner === id)) target.focus({preventScroll:true});
        });
    }, [navOpen, activeSession, location.route, location.param]);
    // The chats that have a turn running now (the board reads the same list). The count is what makes this redraw when one starts or ends.
    const liveCount = useStore(s => s.liveChats);
    const working = new Set(liveCount ? liveChatIds() : []);
    const [removeWorkspaceId, setRemoveWorkspaceId] = useState<string | null>(null);
    const [menuId, setMenuId] = useState<string | null>(null);
    const [renameId, setRenameId] = useState<string | null>(null);
    const [renameWsId, setRenameWsId] = useState<string | null>(null), [wsName, setWsName] = useState('');
    const [name, setName] = useState('');
    const [deleteId, setDeleteId] = useState<string | null>(null);
    // Move a chat to another workspace (#6051): the chat and the workspace picked in the dialog.
    const [moveChat, setMoveChat] = useState<string | null>(null), [destination, setDestination] = useState('');
    const [deleteDamagedId, setDeleteDamagedId] = useState<string | null>(null);
    const [folders, setFolders] = useState<Record<string, boolean>>({});
    const menuTrigger = useRef<HTMLElement | null>(null);
    const previousCompact = useRef(compact);
    useLayoutEffect(() => {
        const changed = previousCompact.current !== compact;
        previousCompact.current = compact;
        if ((collapsed || changed) && menuId) {
            setMenuId(null);
            if (collapsed) focusNavigation('.sidebar-opener button');
        }
    }, [collapsed, compact, menuId]);
    useLayoutEffect(() => {
        if (!compact || !navOpen || !containerRef.current) return;
        // Leave the close scrim reachable at high interface zoom (WebView2 may
        // report CSS viewport units in a different coordinate system).
        const nav = containerRef.current;
        const fit = () => {
            const { viewport, scale } = measureFrame();
            nav.style.maxWidth = Math.max(0, viewport.width / scale - 38) + 'px';
        };
        fit();
        window.addEventListener('resize', fit);
        return () => { nav.style.maxWidth = ''; window.removeEventListener('resize', fit); };
    }, [compact, navOpen, containerRef]);
    function handleToggleSidebar() {
        runCommand('sidebar');
        if (!compact) focusNavigation('.sidebar-opener button');
    }
    const remoteChoice = useStore(s => location.route === 'chat' ? s.remoteModel : null), remoteProviders = useStore(s => s.providers);
    const remoteStatus = remoteReadiness(remoteProviders, remoteChoice, useStore(s => s.providersLoading));
    const apiIssue = remoteChoice && noModelNotice(null, { remote: remoteStatus });
    const current = remoteChoice ? undefined : library?.variants.find(v => v.id === library.loaded);
    const nativeChipKey = useNative(n => {
        const inst = chatInstance(n);
        if (!inst) return n?.capabilities?.hakuaChatbot ? 'memory-chat' : '';
        const fam = n?.catalog?.families.find(f => f.sizes.some(s => s.id === inst.model));
        const sz = fam?.sizes.find(s => s.id === inst.model);
        return `${Number(!!n?.capabilities?.hakuaChatbot)}\x1f${fam?.title ?? ''}\x1f${inst.label}\x1f${inst.model}\x1f${sz?.model ?? ''}\x1f${inst.gpus.join(',')}\x1f${inst.status}\x1f${inst.phase}`;
    });
    const native = nativeChipKey ? nativeState() : null;
    const forMemory = chatInstance(native);
    const nativeCurrent = remoteChoice ? null : forMemory;
    const nativeFamily = nativeCurrent ? native?.catalog?.families.find(f => f.sizes.some(s => s.id === nativeCurrent.model)) : undefined;
    const nativeSize = nativeFamily?.sizes.find(s => s.id === nativeCurrent!.model);
    // Chat follows the explicit API choice even with a local model running.
    const remoteChosen = chosenRemote(remoteProviders, remoteChoice);
    const modelName = apiIssue ? tr(apiIssue.title) : nativeFamily?.title ?? nativeCurrent?.label ?? (current?.local ? current.name : current?.family) ?? remoteChosen?.model.name ?? tr('Models');
    // The version from the catalog and the card it runs on ("Q2_0 · GPU 2"), not the file id.
    const nativeSecond = nativeCurrent ? [nativeSize?.model ?? nativeCurrent.model.toUpperCase(), nativeCurrent.gpus.length ? nativeCurrent.gpus.map(g => `GPU ${g}`).join(' + ') : ''].filter(Boolean).join(' · ') : null;
    const phase = apiIssue ? 'unavailable' : remoteChosen ? 'idle' : nativeCurrent ? (nativeCurrent.status === 'ready' ? nativeCurrent.phase : nativeCurrent.status) : monitorPhase ?? 'idle';
    const modelQuant = apiIssue ? tr('Manage API models') : phase === 'unavailable' ? tr('Status unavailable') : nativeSecond ?? current?.quant ?? remoteChosen?.connection.name ?? tr('Browse models');
    const muse = useMuseRun();
    const resident = useMuseChat();
    useEffect(() => {
        void museControl();
        const timer = setInterval(() => { if (resident && document.visibilityState === 'visible') void museControl(); }, 1600);
        return () => clearInterval(timer);
    }, [!!resident]);
    const modelState = apiIssue ? { loaded: false, status: 'Status unavailable' } :
        projectedModelState(nativeCurrent, { phase: monitorPhase, phaseLabel }, !!current || !!remoteChosen);
    const chip = sidebarModel({ modelName, modelQuant, modelState, family: nativeFamily?.title ?? current?.family }, !!remoteChosen && !apiIssue,
        remoteChoice ? null : resident ? { label: museLabel(resident.key), deepseek: resident.key === 'dsv41-1214', phase: resident.phase, phaseLabel: phaseName(resident), cards: resident.cards } :
        muse?.busy ? { label: museLabel(muse.key), deepseek: muse.key === 'dsv41-1214', phase: 'generating', phaseLabel: museText('実行中', 'Running'), cards: muse.cards } : null);
    const status = chip.modelState.status;
    const menuWorkspace = workspaces.find(w => w.id === workspaceMenu?.id);
    const clearingWorkspace = workspaces.find(w => w.id === clearChats?.workspaceId);
    const confirmedChatIds = new Set(clearChats?.ids ?? []);
    const clearingChats = sessions.filter(s => !s.pinned && !s.trashedAt && confirmedChatIds.has(s.id) && workspaceIdForSession(workspaces, s) === clearChats?.workspaceId);
    const clearingLive = clearingChats.some(s => working.has(s.id));
    function showFiles(id: string, kind: WorkspaceFileCommand['kind']) {
        setActiveWorkspace(id); setFolders(f => ({ ...f, [id]: true })); setWorkspaceMenu(null);
        setFileCommands(commands => ({ ...commands, [id]: { id: (commands[id]?.id ?? 0) + 1, kind } }));
    }
    // Keep other chat titles out of shared activity indicators.
    const visibleChat = location.route === 'chat' && (!location.param || location.param === activeSession) ? activeSession : null;
    const awayChats = [...working].filter(id => id !== visibleChat);
    const waiting = awayChats.length ? sessions.filter(chat => chat.id !== visibleChat && working.has(chat.id) && attention(chat)).length : 0;
    const progressing = awayChats.length - waiting;
    const workingLine = [
        waiting ? tr('{0} waiting for you', [waiting]) : '',
        progressing === 1 ? tr('1 chat working') : progressing ? tr('{0} chats working', [progressing]) : '',
    ].filter(Boolean).join(' · ') || null;
    const menuSession = sessions.find(s => s.id === menuId);
    const deleteTarget = useStore(s => deleteId ? s.sessions.find(chat => chat.id === deleteId) : null);
    const deleteWorkspace = workspaceIdForSession(workspaces, deleteTarget);
    const matching = useMemo(() => collapsed ? [] : sessions.filter(s => !s.archived && !s.trashedAt).sort((a, b) =>
        Number(!!b.pinned) - Number(!!a.pinned) || (b.updatedAt || '').localeCompare(a.updatedAt || '')), [collapsed, sessions]);
    // Keep chats from removed workspaces reachable, and list each transcript exactly once.
    const groups = useMemo(() => {
        const byWorkspace = new Map<string | null, Session[]>();
        if (workspaces.length) for (const chat of matching) {
            const id = workspaceIdForSession(workspaces, chat);
            const rows = byWorkspace.get(id);
            if (rows) rows.push(chat);
            else byWorkspace.set(id, [chat]);
        }
        return byWorkspace;
    }, [matching, workspaces]);
    function openMenu(id: string, trigger: HTMLElement) { menuTrigger.current = trigger; setMenuId(id); }
    function closeMenu() { setMenuId(null); menuTrigger.current?.focus(); }
    function focusAfterRemoval() {
        const nav = containerRef.current;
        const triggerRow = menuTrigger.current?.closest('.ws__session');
        const slot = nav && triggerRow ? Array.from(nav.querySelectorAll('.ws__session')).indexOf(triggerRow) : -1;
        requestAnimationFrame(() => {
            const rows = nav?.querySelectorAll<HTMLElement>('.navsession');
            const next = compact && nav?.inert ? document.querySelector<HTMLElement>('.sidebar-opener button') :
                rows?.[Math.min(slot, rows.length - 1)] ?? nav?.querySelector<HTMLElement>('.nav-search-open');
            next?.focus({ preventScroll: true });
        });
    }
    function chatRows(rows: Session[]) {
        return <div className="navsessions">
            {tr(rows.slice(0, 20).map(s => <div key={s.id}>
              <div className="ws__session row"><a className="navsession" href={href('chat', s.id)} data-working={working.has(s.id) || undefined} aria-current={activeSession === s.id && location.route === 'chat' ? 'page' : undefined} onClick={e => { if (!e.metaKey && !e.ctrlKey && !e.shiftKey && !e.altKey) { e.preventDefault();
                    if (compact) focusChat.current = s.id;
                    setNavOpen(false);
                    go('chat', s.id);
                    if (window.location.hash === href('chat', s.id)) selectSession(s.id); } }}
                  onKeyDown={e => {
                    if (e.key === 'ContextMenu' || (e.shiftKey && e.key === 'F10')) {
                        e.preventDefault();
                        openMenu(s.id, e.currentTarget);
                    }
                  }}
                  onContextMenu={e => { e.preventDefault(); openMenu(s.id, e.currentTarget); }} title={sessionTitle(s)}>{attention(s) ? <span className="navsession__decision" role="img" aria-label={tr(attention(s))} title={tr(attention(s))}><Icon name="chat" size={15}/></span> : tr(working.has(s.id) ? <span className="navsession__working" role="img" aria-label={tr("Working")} title={tr("Working")}><svg viewBox="0 0 16 16" aria-hidden="true" focusable="false"><circle className="navsession__track" cx="8" cy="8" r="6"/><circle className="navsession__arc" cx="8" cy="8" r="6" pathLength="100"/></svg></span> : null)}<span className="navsession__title">{sessionTitle(s)}</span><DraftMark id={s.id}/>{tr(attention(s) ? <span className="navsession__decision-text" aria-hidden="true">{tr(attention(s))}</span> : s.pinned ? <span aria-label={tr("Pinned")}><Icon name="pin" size={12}/></span> : <span className="navsession__time">{tr(relTimeShort(s.updatedAt))}</span>)}{tr(!working.has(s.id) && isUnread(s, visibleChat) ? <span className="navsession__unread" aria-label={tr("Unread")}/> : null)}</a><button className="st-btn st-btn--icon session-overflow" aria-label={tr("Actions for {0}", [sessionTitle(s)])} onClick={e => openMenu(s.id, e.currentTarget)}><Icon name="ellipsis" size={16}/></button></div>
            </div>))}
            {!rows.length && !offline && !failedCount && <p className="small muted ws__empty">{tr(historyLoading ? 'Loading chats…' : 'No chats yet')}</p>}
        </div>;
    }
    return <>
    <aside className="nav" id="app-sidebar" inert={collapsed} ref={containerRef} aria-label={tr("Main navigation")} aria-modal={navOpen && compact ? true : undefined} role={navOpen && compact ? 'dialog' : undefined} tabIndex={-1}>
      <div className="nav__top">
        <a className="nav__brand" onClick={() => setNavOpen(false)} href={href('chat')} aria-label={tr("Strata — open chat")}><Brand variant="lockup" height={28} decorative/></a>
        <div className="nav__top-actions">
          <button type="button" className="nav__collapse nav-search-open" aria-label={tr("Search chats")} title={tr("Search chats")} aria-haspopup="dialog" onClick={() => runCommand('history')}><Icon name="search" size={18}/></button>
          <button type="button" className="nav__collapse" aria-label={tr('Hide sidebar')} title={tr('Hide sidebar')} onClick={handleToggleSidebar}><Icon name="panel" size={20}/></button>
        </div>
      </div>
      <div className="nav__scroll">
        <button type="button" className="st-btn st-btn--primary nav-new" aria-label={tr("New chat")} title={tr("New chat")} onClick={e => { e.currentTarget.blur(); runCommand('new'); requestAnimationFrame(() => focusChatComposer(document)); }}>
          <Icon name="new-chat" size={18}/><span>{tr("New chat")}</span>
        </button>
        <TaskTree collapsed={collapsed} need={boardNeed}/>
        {!collapsed ? <div className="ws">
          <div className="ws__head"><span className="navgroup__label">{tr(workspaces.length <= 1 ? 'Chats' : 'Workspaces')}</span><div className="ws__tools">
            <IconBtn name="clock" title={tr('Archived chats')} onClick={() => openChatHistory('', { query: '', filter: 'Archived', workspace: '' })}/>
            <IconBtn name="folder-plus" title={tr("Add a workspace folder")} onClick={() => { void pickWorkspace().then(path => path ? addWorkspace(path) : undefined); }}/>
          </div></div>
          {(offline || failedCount > 0) && <HistoryIssue offline={offline} loading={historyLoading}/>}
          {!workspaces.length ? <div className="ws__group">{chatRows(matching)}</div> : workspaces.map(w => {
                const expanded = folders[w.id] !== false;
                return <div className="ws__group" key={w.id}>
              <div className={cx('ws__row', activeWorkspace === w.id && 'is-active')}><button className="ws__name" title={w.path || w.name} aria-expanded={expanded} onContextMenu={event => { event.preventDefault(); setWorkspaceMenu({id: w.id, anchor: event.currentTarget}); }} onClick={() => { setActiveWorkspace(w.id); setFolders(f => ({ ...f, [w.id]: !expanded })); }}><Icon name="chevron" size={14} className={cx('ws__chev', expanded && 'is-open')}/><Icon name="folder" size={17}/><span>{w.name}</span></button><div className="ws__actions"><IconBtn name="new-chat" title={tr("New chat in {0}", [w.name])} onClick={() => { (document.activeElement as HTMLElement | null)?.blur?.(); setActiveWorkspace(w.id); setFolders(f => ({ ...f, [w.id]: true })); setNavOpen(false); runCommand('new'); requestAnimationFrame(() => focusChatComposer(document)); }}/><IconBtn name="pencil" title={tr("Rename {0}", [w.name])} onClick={() => { setWsName(w.name); setNavOpen(false); setRenameWsId(w.id); }}/>{tr(w.id !== 'root' ? <IconBtn name="x" title={tr("Remove {0} from sidebar", [w.name])} onClick={() => { setNavOpen(false); setRemoveWorkspaceId(w.id); }}/> : null)}<button type="button" className="st-btn st-btn--icon workspace-menu-trigger" aria-label={tr('Workspace actions for {0}', [w.name])} title={tr('Workspace actions for {0}', [w.name])} aria-haspopup="menu" aria-expanded={workspaceMenu?.id === w.id} onClick={event => setWorkspaceMenu({ id: w.id, anchor: event.currentTarget })}><Icon name="ellipsis" size={16}/></button></div></div>
              {expanded && chatRows(groups.get(w.id) ?? [])}
              <WorkspaceFiles workspace={w} hidden={!expanded} command={fileCommands[w.id]}/>
            </div>;
            })}
          {groups.has(null) && <div className="ws__group">
            <div className="navgroup__label">{tr('Other')}</div>
            {chatRows(groups.get(null)!)}
          </div>}
          {tr(sessions.length > 20 || sessions.some(s => s.archived || s.trashedAt) ? <button className="ws-view small" onClick={() => runCommand('history')}>{tr("View all chats")}</button> : null)}
          {tr(damaged.length || newer.length ? <div className="ws__group nav-damaged">
            <div className="navgroup__label">{tr("Unreadable chats")}</div>
            <div className="navsessions">
              {tr(damaged.length ? <p className="xs muted nav-damaged__note">{tr("Strata could not read these chat files. You can delete them here.")}</p> : null)}
              {tr(newer.map(id => <div className="ws__session row" key={`newer-${id}`} data-newer-chat=""><span className="navsession navsession--damaged" title={tr("This chat was saved by a newer version of Strata. Update Strata to open it.")}><Icon name="chat" size={16}/><span className="navsession__title">{id}.json</span></span><p className="xs muted nav-damaged__note">{tr("This chat was saved by a newer version of Strata. Update Strata to open it.")}</p></div>))}
              {tr(damaged.map(id => <div className="ws__session row" key={id}>
                <span className="navsession navsession--damaged" title={tr("Strata could not read this chat file, so its messages are not shown.")}><Icon name="chat" size={16}/><span className="navsession__title">{id}.json</span></span>
                <button className="st-btn st-btn--icon session-overflow" aria-label={tr("Delete {0}.json", [id])} title={tr("Delete chat file")} onClick={() => { setNavOpen(false); setDeleteDamagedId(id); }}><Icon name="trash" size={16}/></button>
              </div>))}
            </div>
          </div> : null)}
        </div> : null}
      </div>
      <div className="nav__foot">
        <SidebarUpdateCard collapsed={collapsed}/>
        {status === 'No model loaded' && !workingLine && !remoteChoice ?
          <NavLink route="models" label={tr("Models")} icon="models" current={location.route === 'tuning' ? 'models' : location.route}/> :
        <ModelChip {...chip} workingLine={workingLine} active={['models', 'tuning'].includes(location.route)}/>}
        {tr(native?.capabilities?.hakuaChatbot ? <button type="button" className="st-btn nav-hakua" disabled={hakuaOpening || (!library?.loaded && forMemory?.status !== 'ready')} aria-busy={hakuaOpening} title={tr(hakuaOpening ? 'Preparing memory chat…' : 'Open Hakua memory chat for the loaded model.')} aria-label={tr("Hakua memory chat")} onClick={() => { setHakuaOpening(true); const local=forMemory?.status !== 'ready'; void api.post<{profileKey?: string; profileRoot?: string; runtimeId?: string; memorySessionId?: string; transport?: 'native'}>(local?'/api/hakua/access':'/api/native/hakua-chat', { instanceId: forMemory?.id, ...(!local?{mode:'app'}:{}) }).then(access => { if((local||access.transport==='native') && access.profileKey && access.runtimeId) setLlamaAccess({profileKey:access.profileKey,profileRoot:access.profileRoot,runtimeId:access.runtimeId,memorySessionId:access.memorySessionId,transport:access.transport,nativeInstanceId:!local?forMemory?.id:undefined}); else if(access.profileKey) setHakuaAccess({profileKey:access.profileKey,profileRoot:access.profileRoot}); else pushToast('info', 'Hakua memory chat', 'Opened the local memory page. Enter your own memory key there; the Host key is not used.'); }, error => pushToast('warn', 'Could not open Hakua chat', error instanceof Error ? error.message : String(error))).finally(()=>setHakuaOpening(false)); }}><Icon name="chat" size={18}/><span className="nav__rail-hide">{tr("HakuaChat")}</span></button> : null)}
        <DownloadsDock onReviewStorage={() => { setSettingsSection('Storage'); go('settings'); }}/>
        <NavLink route="tasks" label={tr("Tasks")} icon="clock" current={location.route} badge={boardNeed > 0 ? boardNeed : undefined}/>
        <NavLink route="benchmarks" label={tr("Benchmarks")} icon="gauge" current={location.route}/>
        {spaciousNav ? <NavLink route="monitor" label={tr("Monitor")} icon="activity" current={location.route}/> : null}
        <div className="nav__bottom"><MoreMenu compact={compact} collapsed={collapsed} current={location.route} settingsOpen={location.query.get('settings') === '1' || location.route === 'settings'} spaciousNav={spaciousNav}/></div>
      </div>
    </aside>
    {review && <ChatVersions key={review} id={review}/>}
    {workspaceMenu && menuWorkspace ? <FloatingMenu anchor={workspaceMenu.anchor} title={tr('Workspace actions for {0}', [menuWorkspace.name])} onClose={() => setWorkspaceMenu(null)}>
      <button role="menuitem" className="menu__item" onClick={() => { setActiveWorkspace(menuWorkspace.id); setFolders(f => ({ ...f, [menuWorkspace.id]: true })); runCommand('new'); setWorkspaceMenu(null); setNavOpen(false); }}><Icon name="new-chat"/>{tr('New chat')}</button>
      <button role="menuitem" className="menu__item" onClick={() => showFiles(menuWorkspace.id, 'files')}><Icon name="file"/>{tr('Show files')}</button>
      <button role="menuitem" className="menu__item" onClick={() => showFiles(menuWorkspace.id, 'create-file')}><Icon name="file"/>{tr('New file')}</button>
      <button role="menuitem" className="menu__item" onClick={() => showFiles(menuWorkspace.id, 'create-dir')}><Icon name="folder-plus"/>{tr('New folder')}</button>
      <button role="menuitem" className="menu__item" onClick={() => showFiles(menuWorkspace.id, 'recovery')}><Icon name="trash"/>{tr('Workspace trash')}</button>
      <button role="menuitem" className="menu__item" onClick={() => { setWsName(menuWorkspace.name); setRenameWsId(menuWorkspace.id); setWorkspaceMenu(null); setNavOpen(false); }}><Icon name="pencil"/>{tr('Rename workspace')}</button>
      <button role="menuitem" className="menu__item" onClick={() => { void api.post('/api/workspace/open', { root: menuWorkspace.id, path: '' }).catch(error => pushToast('error', 'Could not open folder', String(error))); setWorkspaceMenu(null); }}><Icon name="folder"/>{tr('Open in app')}</button>
      <button role="menuitem" className="menu__item menu__item--danger" disabled={!sessions.some(s => !s.pinned && !s.trashedAt && workspaceIdForSession(workspaces, s) === menuWorkspace.id)} onClick={() => { setClearChats({ workspaceId: menuWorkspace.id, ids: sessions.filter(s => !s.pinned && !s.trashedAt && workspaceIdForSession(workspaces, s) === menuWorkspace.id).map(s => s.id) }); setWorkspaceMenu(null); setNavOpen(false); }}><Icon name="trash"/>{tr('Delete unpinned chats in folder')}</button>
      {menuWorkspace.id !== 'root' ? <button role="menuitem" className="menu__item" onClick={() => { setRemoveWorkspaceId(menuWorkspace.id); setWorkspaceMenu(null); setNavOpen(false); }}><Icon name="x"/>{tr('Remove from sidebar')}</button> : null}
    </FloatingMenu> : null}
    {llamaAccess?<HakuaLlamaChat access={llamaAccess} onClose={()=>setLlamaAccess(null)} onOpenNativePage={llamaAccess.transport==='native'?()=>{void api.post('/api/native/hakua-chat',{instanceId:llamaAccess.nativeInstanceId}).catch(error=>pushToast('warn',tr('Could not open Hakua chat'),String(error)));}:undefined}/>:null}
    <Dialog open={!!hakuaAccess} compact title={tr("Hakua memory chat")} onClose={() => setHakuaAccess(null)}
      actions={<><Btn onClick={() => setHakuaAccess(null)}>{tr("Close")}</Btn><Btn variant="primary" onClick={() => { if(hakuaAccess) void copyMemoryKey(hakuaAccess.profileKey, tr("API key")); }}>{tr(memoryKeyCopied ? "Copied" : "Copy")}</Btn></>}>
      <p>{tr("Select a memory checkbox on the local page first, then paste this profile key into About → Settings. Confirm consent again before sending.")}</p>
      <label className="input-field"><span>{tr("API key")}</span><input className="st-input" readOnly autoComplete="off" value={hakuaAccess?.profileKey ?? ''} onFocus={event => event.currentTarget.select()}/></label>
      <p className="small muted">{hakuaAccess?.profileRoot}</p>
    </Dialog>
    <Dialog open={!!clearChats && !!clearingWorkspace} compact title={tr('Delete unpinned chats in folder?')} noClose={workspaceBusy} onClose={() => setClearChats(null)} actions={<><Btn disabled={workspaceBusy} onClick={() => setClearChats(null)}>{tr('Cancel')}</Btn><Btn variant="danger" disabled={workspaceBusy || clearingLive || !clearingChats.length} onClick={() => {
                if (clearChats) { setWorkspaceBusy(true); void deleteWorkspaceSessions(clearChats.workspaceId, clearChats.ids).then(deleted => { if (deleted) { setClearChats(null); if (!activeSession || confirmedChatIds.has(activeSession)) go('chat'); } }).finally(() => setWorkspaceBusy(false)); }
            }}>{tr('Delete {0} chats', [clearingChats.length])}</Btn></>}>
      <p><strong>{clearingWorkspace?.name}</strong> · {tr('Move to Trash?')} {tr('You can restore this chat for seven days. Original files stay on your computer.')}</p>
      {clearingLive && <p role="status">{tr('Finish or stop the replies in this folder before deleting its chats.')}</p>}
    </Dialog>
    {tr(menuId && menuSession ? <FloatingMenu anchor={menuTrigger.current} title={tr("Actions for {0}", [sessionTitle(menuSession)])} onClose={closeMenu}>
      <button role="menuitem" className="menu__item" onClick={() => { setName(sessionTitle(menuSession)); setNavOpen(false); setRenameId(menuId); setMenuId(null); }}><Icon name="pencil"/>{tr("Rename")}</button>
      <button role="menuitem" className="menu__item" onClick={() => { togglePin(menuId); closeMenu(); }}><Icon name="pin"/>{tr(menuSession.pinned ? 'Unpin' : 'Pin')}</button>
      {tr((workspaces.length > 1 || (workspaces.length === 1 && !workspaceIdForSession(workspaces, menuSession))) ? <button role="menuitem" className="menu__item" disabled={working.has(menuId)} title={working.has(menuId) ? tr("This chat is still working. Stop it or wait for it to finish, then move it.") : undefined} onClick={() => { const from = workspaceIdForSession(workspaces, menuSession); setDestination(workspaces.find(w => w.id !== from)?.id ?? ''); setNavOpen(false); setMoveChat(menuId); setMenuId(null); }}><Icon name="folder"/>{tr("Move to workspace…")}</button> : null)}
      <button role="menuitem" className="menu__item" disabled={working.has(menuId)}
        title={working.has(menuId) ? tr('Wait for this chat to finish.') : undefined}
        onClick={() => {
            toggleArchive(menuId);
            closeMenu();
            focusAfterRemoval();
        }}><Icon name="folder"/>{tr('Archive')}</button>
      {versions.includes(menuId) && <button role="menuitem" className="menu__item" onClick={() => { reviewChat(menuId); setMenuId(null); setNavOpen(false); }}><Icon name="branch"/>{tr('Compare versions')}</button>}
      <button role="menuitem" className="menu__item menu__item--danger" disabled={working.has(menuId)}
        title={working.has(menuId) ? tr('Wait for this chat to finish.') : undefined}
        onClick={() => { setNavOpen(false); setDeleteId(menuId); setMenuId(null); }}><Icon name="trash"/>{tr('Move to Trash')}</button>
    </FloatingMenu> : null)}
    <Dialog open={!!renameId} compact title={tr("Rename chat")} onClose={() => setRenameId(null)} actions={<><Btn onClick={() => setRenameId(null)}>{tr("Cancel")}</Btn><Btn variant="primary" disabled={!name.trim()} onClick={() => {
                if (renameId)
                    renameSession(renameId, name.trim());
                setRenameId(null);
            }}>{tr("Save name")}</Btn></>}><label className="input-field" htmlFor="chat-name"><span>{tr("Chat name")}</span><input className="st-input" id="chat-name" value={name} onFocus={e => e.currentTarget.select()} onChange={e => setName(e.target.value)}/></label></Dialog>
    {tr(moveChat ? <Dialog open compact title={tr("Move chat to another workspace")} noClose={workspaceBusy} onClose={() => !workspaceBusy && setMoveChat(null)} actions={<><Btn disabled={workspaceBusy} onClick={() => setMoveChat(null)}>{tr("Cancel")}</Btn><Btn variant="primary" disabled={workspaceBusy || !destination || working.has(moveChat)} onClick={() => {
                if (workspaceBusy) return;
                setWorkspaceBusy(true);
                void moveSession(moveChat, destination).then(moved => {
                    if (moved) {
                        setFolders(previous => ({ ...previous, [destination]: true }));
                        setMoveChat(null);
                    }
                }).finally(() => setWorkspaceBusy(false));
            }}>{tr("Move chat")}</Btn></>}><div className="input-field"><span>{tr("Workspace")}</span><Select ariaLabel={tr("Workspace")} translateLabels={false} disabled={workspaceBusy} value={destination} options={workspaces.filter(w => w.id !== workspaceIdForSession(workspaces, sessions.find(s => s.id === moveChat))).map(w => ({ value: w.id, label: w.name, title: w.path }))} onChange={setDestination}/></div><p className="small muted">{tr(working.has(moveChat) ? "This chat is still working. Stop it or wait for it to finish, then move it." : "The chat is listed under this workspace. Its next answer works in that workspace’s folder, unless you chose a folder for this chat.")}</p></Dialog> : null)}
    <Dialog open={!!renameWsId} compact title={tr("Rename workspace")} onClose={() => setRenameWsId(null)} actions={<><Btn onClick={() => setRenameWsId(null)}>{tr("Cancel")}</Btn><Btn variant="primary" disabled={!wsName.trim()} onClick={() => {
                if (renameWsId)
                    void renameWorkspace(renameWsId, wsName.trim());
                setRenameWsId(null);
            }}>{tr("Save name")}</Btn></>}><label className="input-field" htmlFor="workspace-name"><span>{tr("Workspace name")}</span><input className="st-input" id="workspace-name" value={wsName} onFocus={e => e.currentTarget.select()} onChange={e => setWsName(e.target.value)}/></label><p className="small muted">{tr("Only the name changes. The folder stays where it is.")}</p></Dialog>
    <Dialog open={!!deleteId} compact title={tr('Move to Trash?')} onClose={() => setDeleteId(null)}
      actions={<><Btn data-initial-focus onClick={() => setDeleteId(null)}>{tr("Keep chat")}</Btn>
        <Btn variant="primary" disabled={!deleteTarget || working.has(deleteTarget.id)} onClick={() => {
          if (deleteId) void changeTrash(deleteId).then(changed => { if (changed) focusAfterRemoval(); });
          setDeleteId(null);
        }}>{tr('Move to Trash')}</Btn></>}>
      <p>{deleteTarget && <><strong>{sessionTitle(deleteTarget)}</strong> · {workspaces.find(w => w.id === deleteWorkspace)?.name ?? deleteTarget.workspace}<br/></>}
        {tr('You can restore this chat for seven days. Original files stay on your computer.')}</p>
    </Dialog>
    <Dialog open={!!deleteDamagedId} compact title={tr("Delete this chat file?")} onClose={() => setDeleteDamagedId(null)} actions={<><Btn onClick={() => setDeleteDamagedId(null)}>{tr("Keep file")}</Btn><Btn variant="danger" onClick={() => {
                if (deleteDamagedId)
                    void deleteDamagedChat(deleteDamagedId);
                setDeleteDamagedId(null);
            }}>{tr("Delete file")}</Btn></>}><p>{tr("Strata could not read this chat file, so its messages are not shown.")}</p></Dialog>
    <Dialog open={!!removeWorkspaceId} title={tr("Remove workspace from sidebar?")} noClose={workspaceBusy} onClose={() => setRemoveWorkspaceId(null)} actions={<><Btn disabled={workspaceBusy} onClick={() => setRemoveWorkspaceId(null)}>{tr("Keep workspace")}</Btn><Btn disabled={workspaceBusy} onClick={() => {
                if (removeWorkspaceId) {
                    setWorkspaceBusy(true);
                    void removeWorkspace(removeWorkspaceId).then(() => setRemoveWorkspaceId(null)).finally(() => setWorkspaceBusy(false));
                }
            }}>{tr("Remove from sidebar")}</Btn></>}><p>{tr("Files stay on your computer. Add this folder again to reopen its chats.")}</p></Dialog>
    {recentOpen && historyView && <AllChats active={visibleChat} attention={attention} sessions={sessions} working={working} initial={historyView} onClose={closeSearch}/>}
  </>;
}

function ModelChip({ modelName, modelQuant, modelState, family, workingLine, active }: SidebarModel & {
    workingLine: string | null;
    active: boolean;
}) {
    const status = modelState.phaseLine ?? modelState.status;
    const modelLine = modelState.loaded ? workingLine ?? modelQuant : tr(status);
    const state = modelState.status === 'Ready' ? 'ready' : ['Reading prompt', 'Thinking', 'Generating', 'Loading', 'Stopping'].includes(modelState.status) ? 'busy' : 'off';
    const label = tr("{0} \u00B7 {1}", [modelName, modelLine]);
    const title = modelState.phaseLine && modelLine !== workingLine ? label :
        tr("{0} \u00B7 {1} \u00B7 {2}", [modelName, modelLine, modelLine === workingLine ? modelQuant : tr(modelState.status)]);
    return <button className="enginechip" data-state={state} data-active={active || undefined}
        aria-current={active ? 'page' : undefined} onClick={() => go('models')} title={title}
        aria-label={modelLine === workingLine ? title : label}>
        <span className="enginechip__family"><Icon name={modelFamilyIcon(family)} size={20}/><span className="enginechip__dot"/></span>
        <span className="enginechip__text nav__rail-hide">
            <span className="enginechip__title">{modelName}</span><span className="enginechip__sub">{modelLine}</span>
        </span>
    </button>;
}

function MatchText({ text, term }: { text: string; term: string }) {
    const at = term ? text.toLowerCase().indexOf(term) : -1;
    return at < 0 ? <>{text}</> : <>{text.slice(0, at)}<mark>{text.slice(at, at + term.length)}</mark>{text.slice(at + term.length)}</>;
}

function HistoryIssue({ offline, loading, onRetry }: { offline: boolean; loading: boolean; onRetry?: () => void }) {
    return <div className="chat-read-failure" role="status">
        <span>{onRetry && <Icon name="info" size={17}/>}{tr(offline ? 'Chat history unavailable' : 'Some chats couldn’t be loaded.')}</span>
        <Btn size="sm" disabled={loading} onClick={() => {
            onRetry?.();
            void retryChatHistory();
        }}>{tr(loading ? 'Loading…' : 'Retry')}</Btn>
    </div>;
}

function AllChats({ active, attention, sessions, working, initial, onClose }: {
    active: string | null;
    attention: (chat: Session) => string;
    sessions: Session[];
    working: Set<string>;
    initial: HistoryView;
    onClose: () => void;
}) {
    const loading = useStore(s => s.historyLoading);
    const offline = useStore(s => s.historyOffline);
    const failed = useStore(s => s.historyFailures.length > 0);
    const [purge, setPurge] = useState<Session[]>([]);
    const [bulkSelected, setBulkSelected] = useState<ReadonlySet<string> | null>(null);
    const [confirmBulk, setConfirmBulk] = useState(false);
    const [saving, setSaving] = useState(false);
    const [results, setResults] = useState<{ index: string; term: string; matches?: Awaited<ReturnType<typeof searchLibrary>> }>();
    const [retry, setRetry] = useState(0);
    const request = useRef(0);
    const workspaces = useStore(s => s.workspaces);
    const [view, setView] = useState(initial);
    const [cursor, setCursor] = useState(initial.selectedId);
    const { query, filter, workspace } = view;
    const historyId = useId();
    const term = query.trim().toLowerCase();
    const input = useRef<HTMLInputElement>(null);
    const ime = useImeKeys();
    const local = filter === 'Drafts';
    const showDrafts = local || sessions.some(s => !s.trashedAt && hasDraft(s.id));
    const search = !local && filter !== 'Trash' && term && sessions.some(s => s.summary && !s.trashedAt) ? term : '';
    // A summary may change without adding/removing a row. Do not retain its
    // obsolete excerpt or restart host search on every live text delta.
    const indexKey = useMemo(() => search ? sessions.filter(s => s.summary && !s.trashedAt)
        .map(s => s.id + '/' + (s.summary!.revision ?? s.updatedAt)).join('|') : '', [sessions, search]);
    const searching = !!search && (results?.term !== search || results.index !== indexKey);
    const searchFailed = !!search && !searching && !results?.matches;
    const incomplete = offline || failed || searchFailed;
    useEffect(() => {
        const controller = new AbortController();
        const timer = search ? setTimeout(() => {
            void searchLibrary(search, controller.signal).then(matches => {
                if (!controller.signal.aborted) setResults({ index: indexKey, term: search, matches });
            }, () => { if (!controller.signal.aborted) setResults({ index: indexKey, term: search }); });
        }, 55) : undefined;
        return () => { controller.abort(); clearTimeout(timer); };
    }, [search, retry, indexKey]);
    useEffect(() => () => { ++request.current; }, []);
    const listId = useId();
    const list = useListWindow(JSON.stringify([filter, workspace, term]));
    // Streaming replaces a session. Reuse earlier hits for the other conversations.
    const firstHits = useMemo(() => new WeakMap<Session, HistoryMatch | null>(), [term]);
    const allMatching = useMemo(() => {
        const result = [];
        for (const chat of sessions) {
            if (!!chat.trashedAt !== (filter === 'Trash')) continue;
            if (local) {
                if (!hasDraft(chat.id)) continue;
            } else if (filter === 'Archived' ? !chat.archived : filter !== 'Trash' && chat.archived && (!term || filter !== 'All')) continue;
            const blocked = attention(chat);
            const busy = working.has(chat.id) || !!blocked;
            const state = busy ? blocked || 'Working' : isUnread(chat, active) ? 'Unread' : '';
            if ((filter === 'Unread' && state !== 'Unread') || (filter === 'Working' && !busy)) continue;
            const id = workspaceIdForSession(workspaces, chat);
            if (workspace && id !== workspace) continue;
            const title = sessionTitle(chat);
            let first = local ? undefined : chat.summary && !searching && results?.term === search && search ? results.matches?.get(chat.id) : firstHits.get(chat);
            if (!local && term && filter !== 'Trash' && !chat.summary && first === undefined) {
                first = historyMatches(chat, term, true)[0] ?? null;
                firstHits.set(chat, first);
            }
            if (term && !first && !title.toLowerCase().includes(term) &&
                !(local && draftText(chat.id).toLowerCase().includes(term))) continue;
            result.push({
                chat, title, state, first,
                workspaceName: workspaces.find(w => w.id === id)?.name || chat.workspace?.split(/[\\/]/).at(-1),
            });
        }
        // Keep archived results identifiable and below active ones.
        return result.sort((a, b) => Number(!!a.chat.archived) - Number(!!b.chat.archived)
            || Number(!!b.chat.pinned) - Number(!!a.chat.pinned)
            || (b.chat.updatedAt || '').localeCompare(a.chat.updatedAt || ''));
    }, [active, attention, sessions, workspaces, firstHits, term, workspace, filter, working, search, searching, results]);
    // A summary-only hit may disappear while its excerpt is refreshed.
    // Never redirect Enter (or the active descendant) to a different chat.
    const position = allMatching.findIndex(r => r.chat.id === cursor);
    const index = cursor && (searching || searchFailed) ? position : Math.max(0, position);
    const selected = allMatching[index]?.chat;
    // Keep the keyboard target stable through partial history loading and stream updates.
    useLayoutEffect(() => {
        if (!selected) return;
        if (selected.id !== cursor) setCursor(selected.id);
        list.reveal(index);
        document.getElementById(listId + '-' + index)?.scrollIntoView({ block: 'nearest' });
    }, [selected?.id, cursor, index, list.end, listId]);
    function update(patch: Partial<HistoryView>) {
        ++request.current;
        setCursor(undefined);
        setView(previous => ({ ...previous, ...patch }));
        if (list.root.current) list.root.current.scrollTop = 0;
    }
    async function choose(row: Session) {
        setCursor(row.id);
        if (row.trashedAt) { input.current?.focus(); return; }
        const ticket = ++request.current;
        const chat = row.summary ? await ensureFullChat(row.id) : row;
        if (!chat || ticket !== request.current) return;
        const ids = local ? [] : historyMatches(chat, term).map(match => match.messageId);
        setHistoryJump({ sessionId: chat.id, view: { ...view, selectedId: chat.id }, messages: ids, index: 0 });
        selectSession(chat.id);
        go('chat', chat.id);
        onClose();
    }
    function reset() {
        update({ query: '', filter: 'All', workspace: '' });
        input.current?.focus();
    }
    const filtered = !!term || !!workspace || filter !== 'All';
    const eligible = allMatching.map(row => row.chat).filter(chat => !chat.trashedAt && !chat.pinned);
    const bulkIds = eligible.filter(chat => bulkSelected?.has(chat.id)).map(chat => chat.id);
    const bulkLive = bulkIds.some(id => working.has(id));
    function toggleBulkSelect(id: string) {
        setBulkSelected(previous => {
            const next = new Set(previous);
            if (next.has(id)) next.delete(id); else next.add(id);
            return next;
        });
    }
    function closeBulk() {
        setBulkSelected(null);
        setConfirmBulk(false);
        input.current?.focus();
    }
    async function deleteBulkSelected() {
        if (!bulkIds.length || bulkLive || saving || offline || loading || searching || incomplete) return;
        setSaving(true);
        try { if (await deleteSelectedSessions(bulkIds, workspace || undefined)) closeBulk(); }
        finally { setSaving(false); }
    }
    return <><Dialog open className="all-chats history-finder" title={tr('Search chats')} hideTitle noClose onClose={onClose}>
      <div className="history-query">
        <Icon name="search" size={21}/>
        <input ref={input} type="search" data-initial-focus aria-label={tr("Search all chats")} placeholder={tr(local ? 'Search drafts in saved chats in this window…' : 'Search chats…')}
            value={query} onChange={e => update({ query: e.target.value })} {...ime.events}
            role="combobox" aria-controls={listId} aria-describedby={historyId} aria-expanded="true" aria-autocomplete="list"
            aria-activedescendant={selected && index < list.end ? listId + '-' + index : undefined}
            onKeyDown={e => {
                if (ime.owns(e) || !selected) return;
                if (e.key === 'Enter') { e.preventDefault(); choose(selected); }
                else if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
                    e.preventDefault();
                    const next = index + (e.key === 'ArrowUp' ? -1 : 1);
                    ++request.current;
                    setCursor(allMatching[Math.max(0, Math.min(next, allMatching.length - 1))].chat.id);
                }
            }}/>
        {query && <IconBtn name="x" size={15} title={tr('Clear search')} onClick={() => { update({ query: '' }); input.current?.focus(); }}/>}
        <button type="button" className="history-escape" onClick={onClose} aria-label={tr('Close search')}>{tr('Esc')}</button>
      </div>
      <div className="history-filters" role="group" aria-label={tr("All chats")}>
        {(['All', ...(showDrafts ? ['Drafts'] : []), 'Working', 'Unread', 'Archived', 'Trash'] as ChatFilter[]).map(label =>
          <Btn key={label} size="sm" variant={filter === label ? 'primary' : 'ghost'} aria-pressed={filter === label}
              onClick={() => {
                  // A query entered in Drafts must never cross into host search.
                  update({ filter: label, ...(local && label !== 'Drafts' ? {query: ''} : {}) });
                  input.current?.focus();
              }}>{tr(label)}</Btn>)}
        {workspaces.length > 1 && <Select ariaLabel={tr('Workspace')} translateLabels={false} value={workspace}
            options={[{ value: '', label: tr('All workspaces') }, ...workspaces.map(w => ({ value: w.id, label: w.name, title: w.path }))]}
            onChange={value => update({ workspace: value })}/>}
        {!local && filter !== 'Trash' && eligible.length > 0 &&
          <Btn size="sm" variant="ghost" icon="trash" disabled={loading || incomplete || searching || saving || offline}
               onClick={() => setBulkSelected(new Set())}>{tr('Select unpinned chats ({0})', [eligible.length])}</Btn>}
      </div>
      {searchFailed && <div className="chat-read-failure" role="status">{tr('Results may be incomplete')}<Btn size="sm" onClick={() => {setResults(undefined); setRetry(n => n + 1);}}>{tr('Retry')}</Btn></div>}
      {(offline || failed) && <HistoryIssue offline={offline} loading={loading} onRetry={() => input.current?.focus()}/>}
      <div className="all-chats__rows" ref={list.root}>
        <div id={listId} role="listbox" aria-label={tr('Search results')} aria-busy={loading || searching}>
          {allMatching.slice(0, list.end).map(({chat, title, first, state, workspaceName}, i) => {
            const expiry = chat.trashedAt && Date.parse(chat.trashedAt);
            const expiryText = expiry && Number.isFinite(expiry)
                ? tr("Deletes {0}", [new Date(expiry + TRASH_RETENTION_MS).toLocaleString(undefined, { month: 'short', day: 'numeric', hour: 'numeric', minute: '2-digit' })]) : '';
            return <button data-list-item className="recent-chat history-hit" key={chat.id} id={listId + '-' + i}
                role="option" aria-selected={i === index} tabIndex={-1} onClick={() => choose(chat)}>
              <Icon name={local ? 'pencil' : chat.pinned ? 'pin' : 'chat'} size={18}/>
              <span className="history-copy"><b><MatchText text={title} term={term}/></b>
                {local ? <small>{tr('Unsent draft')}</small> : first && <small><MatchText text={first.excerpt} term={term}/></small>}
              </span>
              <span className="history-location">{workspaceName}
                {!chat.trashedAt && <small>{chat.archived ? tr('Archived') : [state && tr(state), tr(relTime(chat.updatedAt))].filter(Boolean).join(' · ')}</small>}
                {expiryText && <small>{expiryText}</small>}
              </span>
            </button>;
          })}
        </div>
        {list.more(allMatching.length)}
        {!loading && !searching && !incomplete && !allMatching.length && <Empty icon={filtered ? 'search' : 'chat'} title={tr(filter === 'Trash' && !term && !workspace ? 'Trash is empty' : filtered ? 'No matching chats' : 'No chats yet')}
          action={filtered ? <div className="row">
              {workspace && <Btn onClick={() => { update({workspace:''}); input.current?.focus(); }}>{tr('Search all workspaces')}</Btn>}
              <Btn onClick={reset}>{tr('Clear filters')}</Btn></div>
            : <Btn variant="primary" icon="new-chat" onClick={() => { onClose(); runCommand('new'); }}>{tr('New chat')}</Btn>}/>}
      </div>
      <div className="history-footer" id={historyId} data-trash={filter === 'Trash' || undefined}>
        {selected?.trashedAt ? <>
          <Btn size="sm" disabled={saving} onClick={() => {
            setSaving(true);
            void changeTrash(selected.id, true).finally(() => { setSaving(false); input.current?.focus(); });
          }}>{tr('Restore')}</Btn>
          <Btn size="sm" disabled={saving} onClick={() => setPurge([selected])}>{tr('Delete permanently')}</Btn>
          {!term && !workspace && allMatching.length > 1 && <Btn size="sm" variant="ghost" disabled={saving || incomplete || loading}
            onClick={() => setPurge(allMatching.map(row => row.chat))}>{tr('Empty Trash')}</Btn>}
        </> : selected?.archived ? <>
            <Btn size="sm" onClick={() => {toggleArchive(selected.id); input.current?.focus();}}>{tr('Restore selected chat')}</Btn>
            <Btn size="sm" variant="ghost" onClick={() => {void changeTrash(selected.id); input.current?.focus();}}>{tr('Move to Trash')}</Btn>
          </>
          : selected && <>{!local && <Btn size="sm" variant="ghost" disabled={working.has(selected.id)}
            onClick={() => {void changeTrash(selected.id); input.current?.focus();}}>{tr('Move to Trash')}</Btn>}<span aria-hidden="true">↑ ↓ &nbsp; {tr('Navigate')}</span><span aria-hidden="true">↵ &nbsp; {tr(local ? 'Open draft' : term ? 'Open match' : 'Open chat')}</span></>}
        <span role="status">{tr(loading || searching ? 'Searching older chats…' : incomplete ? 'Results may be incomplete' : allMatching.length === 1 ? '1 chat' : '{0} chats', [allMatching.length])}</span>
      </div>
    </Dialog>
    <Dialog open={bulkSelected !== null} title={tr(confirmBulk ? 'Move to Trash?' : 'All chats')} noClose={saving} onClose={() => !saving && closeBulk()}
        actions={<>
            <Btn disabled={saving} onClick={() => confirmBulk ? setConfirmBulk(false) : closeBulk()}>{tr('Cancel')}</Btn>
            {!confirmBulk && <Btn disabled={!bulkIds.length} onClick={() => setBulkSelected(new Set())}>{tr('Clear selection')}</Btn>}
            <Btn variant="danger" disabled={!bulkIds.length || bulkLive || offline || saving || loading || searching || incomplete}
                onClick={() => confirmBulk ? void deleteBulkSelected() : setConfirmBulk(true)}>{tr('Move to Trash')} ({bulkIds.length})</Btn>
        </>}>
        {confirmBulk ? <p>{tr('You can restore this chat for seven days. Original files stay on your computer.')}</p> :
            <div className="stack">
              <Btn size="sm" onClick={() => setBulkSelected(new Set(eligible.filter(chat => !working.has(chat.id)).map(chat => chat.id)))}>
                {tr('Select unpinned chats ({0})', [eligible.filter(chat => !working.has(chat.id)).length])}
              </Btn>
              {bulkSelected && eligible.map(chat => <label key={chat.id} className="check-row">
                <input type="checkbox" aria-label={tr('Select {0} for deletion', [sessionTitle(chat)])}
                    checked={bulkSelected.has(chat.id)} disabled={working.has(chat.id)} onChange={() => toggleBulkSelect(chat.id)}/>
                <span>{sessionTitle(chat)} · {tr(relTime(chat.updatedAt))}</span>
              </label>)}
            </div>}
        {bulkLive && <p role="status">{tr('Finish or stop the replies in the selected chats before deleting them.')}</p>}
    </Dialog>
    <Dialog open={!!purge.length} compact title={tr(purge.length > 1 ? 'Empty Trash?' : 'Delete permanently?')}
      onClose={() => setPurge([])} actions={<>
        <Btn data-initial-focus onClick={() => setPurge([])}>{tr('Cancel')}</Btn>
        <Btn variant="danger" onClick={() => {
          for (const chat of purge) if (sessions.includes(chat) && chat.trashedAt) deleteSession(chat.id);
          setSaving(true);
          void flushSessions().finally(() => { setSaving(false); input.current?.focus(); });
          setPurge([]);
        }}>{tr('Delete permanently')}</Btn>
      </>}>
        <p><strong>{purge.length === 1 ? sessionTitle(purge[0]) : tr('{0} chats', [purge.length])}</strong></p>
        <p>{tr('This removes the selected chats and saved versions. You can’t undo this.')}</p>
    </Dialog></>;
}

function NavLink({ route, label, icon, current, meta, badge }: {
    route: Route;
    label: string;
    icon: IconName;
    current: string;
    meta?: string;
    badge?: number;
}) {
    return <a className="navitem" href={href(route)} aria-current={current === route ? 'page' : undefined} title={badge ? `${tr(label)} · ${tr("{0} need your attention", [badge])}` : tr(label)} aria-label={tr(label)} onClick={() => setNavOpen(false)}><Icon name={icon}/><span className="navitem__text">{tr(label)}</span>{badge ? <span className="navcount navitem__badge" title={tr("{0} need your attention", [badge])}><span className="sr-only">{tr("{0} need your attention", [badge])}</span><span aria-hidden="true">{badge}</span></span> : null}{tr(meta ? <span className="navitem__meta">{tr(meta)}</span> : null)}</a>;
}
function MoreMenu({ current, settingsOpen, spaciousNav, compact, collapsed }: {
    compact: boolean;
    collapsed: boolean;
    current: string;
    settingsOpen: boolean;
    spaciousNav: boolean;
}) {
    const [open, setOpen] = useState(false);
    const [quitOpen, setQuitOpen] = useState(false);
    const appMode = useAppMode();
    const updateWaiting = useStrataUpdateWaiting();
    const ref = useRef<HTMLButtonElement>(null);
    const theme = useStore(s => s.theme), systemDark = useMedia('(prefers-color-scheme: dark)');
    const dark = theme === 'dark' || theme === 'system' && systemDark;
    const previousLayout = useRef({spaciousNav, compact});
    useLayoutEffect(() => {
        const changed = previousLayout.current.spaciousNav !== spaciousNav || previousLayout.current.compact !== compact;
        previousLayout.current = {spaciousNav, compact};
        if (!open || (!collapsed && !changed)) return;
        setOpen(false);
        // A portal outlives its trigger when we enter compact mode. Restore
        // only if another control or dialog has not already claimed focus.
        focusNavigation(collapsed ? '.sidebar-opener button' : '.nav__more');
    }, [collapsed, compact, spaciousNav, open]);
    const overflowRoutes = spaciousNav
        ? ([{ route: 'skills', label: 'Skills', icon: 'skills' }, { route: 'serving', label: 'Serving', icon: 'link' }] as const)
        : ([{ route: 'skills', label: 'Skills', icon: 'skills' }, { route: 'monitor', label: 'Monitor', icon: 'activity' }, { route: 'serving', label: 'Serving', icon: 'link' }] as const);
    const overflowActive = overflowRoutes.some(d => d.route === current) || settingsOpen;
    const leaveMenu = () => { setOpen(false); setNavOpen(false); };
    return <>
      <button ref={ref} className="navitem nav__more" title={tr("More")} aria-label={tr("More")} aria-haspopup="menu" aria-expanded={open}
        data-active={overflowActive || undefined} aria-current={overflowActive ? 'page' : undefined}
        onClick={() => setOpen(v => !v)} onKeyDown={e => {
          if (e.key === 'ArrowDown') { e.preventDefault(); setOpen(true); }
        }}>
        <Icon name="ellipsis"/><span className="navitem__text">{tr("More")}</span>
      </button>
      {open && <FloatingMenu anchor={ref.current} side width={274} title={tr("More")} onClose={() => setOpen(false)}>
        {overflowRoutes.map(d => <a key={d.route} role="menuitem" className="menu__item" aria-current={current === d.route && !settingsOpen ? 'page' : undefined} href={href(d.route)} onClick={leaveMenu}>
          <Icon name={d.icon}/>{tr(d.label)}
        </a>)}
        <div className="more-separator" role="separator"/>
        {(compact || collapsed) && updateWaiting && <button type="button" role="menuitem" className="menu__item" onClick={() => { leaveMenu(); openUpdateReview(); }}>
          <Icon name="download"/>{tr('Update available')}
        </button>}
        <button type="button" role="menuitem" className="menu__item" onClick={() => { setOpen(false); setTheme(dark ? 'light' : 'dark'); }}>
          <Icon name={dark ? 'sun' : 'moon'}/>{tr(dark ? 'Light mode' : 'Dark mode')}
        </button>
        <button type="button" role="menuitem" className="menu__item" aria-current={settingsOpen ? 'page' : undefined} aria-label={tr('Settings')} onClick={() => { leaveMenu(); go('settings'); }}>
          <Icon name="settings"/>{tr("Settings")}
        </button>
        {appMode.canQuit && <><div className="more-separator" role="separator"/>
          <button type="button" role="menuitem" className="menu__item" aria-label={tr('Quit Strata')} onClick={() => { setOpen(false); setNavOpen(false); setQuitOpen(true); }}>
            <Icon name="x"/>{tr("Quit Strata")}…
          </button>
        </>}
      </FloatingMenu>}
      <QuitStrataDialog open={quitOpen} onClose={() => setQuitOpen(false)}/>
    </>;
}
