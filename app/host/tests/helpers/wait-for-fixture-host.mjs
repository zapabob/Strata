import {setTimeout as delay} from 'node:timers/promises';

// The child resolves Windows Known Folders and probes hardware before listen.
// Bound each health check as well as the whole cold start. Product responses
// and shutdown keep their own deadlines.
export async function waitForFixtureHost(child, port, budgetMs = 45_000) {
  const end = performance.now() + budgetMs;
  let last = 'not listening';
  while (child.exitCode === null && !child.signalCode && performance.now() < end) {
    try {
      const response = await fetch(`http://127.0.0.1:${port}/api/health`,
        {signal: AbortSignal.timeout(1000), redirect: 'error'});
      await response.body?.cancel();
      if (response.ok) return;
      last = `HTTP ${response.status}`;
    } catch (error) {
      last = error.cause?.code ?? error.name;
    }
    await delay(100);
  }
  throw new Error(`fixture host failed to start (exit ${child.exitCode}, last probe ${last})`);
}
