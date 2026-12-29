import { StrictMode, useEffect, useLayoutEffect, useState } from 'react';
import { createRoot } from 'react-dom/client';
import './styles/kit/tokens.css';
import './styles/kit/components.css';
import './styles/app.css';
import { prepareUiResume } from './lib/ui-resume';
import { installHostToken } from './lib/host-token';
import { App } from './app/App';
import { installDropGuard } from './components/DropZone';
import { startRecovery } from './lib/recovery';
import renderer from '../package.json';
import { buildMismatch } from './lib/build-identity';
import { catalogLoaded, currentLanguage, translationsReady } from './lib/i18n';

function Startup() {
  const [status, setStatus] = useState<{ ready: boolean; error: string }>({ ready: false, error: '' });
  // The commit proves React mounted, even when the version check shows recovery.
  useLayoutEffect(() => { window.dispatchEvent(new Event('strata-renderer-ready')); }, []);
  useEffect(() => {
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 10000);
    let disposed = false;
    void (async () => {
      try {
        const response = await fetch('/api/app/build', { cache: 'no-store', signal: controller.signal });
        if (!response.ok) throw new Error('The app service did not return its installed version.');
        const mismatch = buildMismatch(renderer.version, await response.json());
        if (!disposed) setStatus({ ready: !mismatch, error: mismatch ?? '' });
      } catch {
        if (!disposed) setStatus({ ready: false, error: 'The app service could not be reached. Close and reopen Strata.' });
      } finally { clearTimeout(timer); }
    })();
    return () => { disposed = true; clearTimeout(timer); controller.abort(); };
  }, []);
  if (status.ready) return <App />;
  return <main className="app-recovery" role={status.error ? 'alert' : 'status'}>
    <h1>{status.error ? 'Strata could not start' : 'Starting Strata…'}</h1>
    <p>{status.error || 'Checking the installed app.'}</p>
    {status.error && <p>Reinstall the complete matching Hakua release if this continues. Keep your model files and memories.</p>}
    <button type="button" onClick={() => location.reload()}>Reload</button>
  </main>;
}
const el = document.getElementById('root');
if (!el) throw new Error('#root missing');

installHostToken();   // #7130: before any request, the page's changes carry the host's launch secret
installDropGuard();
startRecovery();

const syncWindowVisibility = () => {
  document.documentElement.toggleAttribute('data-window-hidden', document.visibilityState === 'hidden');
};
syncWindowVisibility();
document.addEventListener('visibilitychange', syncWindowVisibility);

// Only the locale can fall back. The bounded journal read must still finish
// before the editor mounts, even when the translation chunk never arrives.
const preferred = currentLanguage();
const strings = translationsReady().catch(() => undefined);
function Opening() {
  const [, refresh] = useState(0);
  useEffect(() => {
    performance.mark('strata-first-commit');
    let mounted = true;
    void strings.then(() => {
      if (mounted && preferred !== 'en' && currentLanguage() === preferred && catalogLoaded(preferred)) refresh(1);
    });
    return () => { mounted = false; };
  }, []);
  return <Startup />;
}

let deadline: ReturnType<typeof setTimeout>;
const locale = Promise.race([strings, new Promise<void>(resolve => {
  deadline = setTimeout(() => { performance.mark('strata-language-fallback'); resolve(); }, 1200);
})]).finally(() => clearTimeout(deadline));

void Promise.all([locale, prepareUiResume()]).then(() => {
  createRoot(el).render(
    <StrictMode>
      <Opening />
    </StrictMode>,
  );
});

import './styles/annotation-fixes.css';
import './styles/files.css';
import './styles/interactions.css';

// Loaded last: the shared depth, material and interaction treatment. See the
// header of the file for the order of the layers and why it sits here.
import './styles/liquid.css';
