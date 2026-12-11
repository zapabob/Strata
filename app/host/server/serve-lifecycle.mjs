// Model changes are exclusive. A failed release must never race a new load.
export function transitionRefusal({changing, storage, native, requests, turns, memory, busy}) {
  if (changing || storage || busy || native.jobs.some(j => ['running','cancelling'].includes(j.state)) ||
      native.instances.some(i => ['loading','unloading'].includes(i.status))) return 'Wait for the current model operation to finish.';
  if (turns || memory || requests.some(r => ['queued','generating'].includes(r.state)) ||
      native.instances.some(i => i.status === 'ready' && i.phase && !['idle','unavailable'].includes(i.phase)))
    return 'Finish or cancel the current replies before switching models.';
  return null;
}

export function recordSuccess(previous, id, now = new Date().toISOString()) {
  return [{id, servedAt:now}, ...(Array.isArray(previous) ? previous : []).filter(row => row.id !== id)];
}
export function forgetSuccess(previous, id) {
  return (Array.isArray(previous) ? previous : []).filter(row => row.id !== id);
}
