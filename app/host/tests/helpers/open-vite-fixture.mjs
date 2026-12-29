// Vite compiles these fixtures on demand. An API response alone does not
// guarantee that React has rendered a stable target for the first interaction.
export async function openViteFixture(page, url, control, {native = false} = {}) {
  const timeout = 60_000;
  await Promise.all([
    native && page.waitForResponse(r => r.url().endsWith('/api/native'), {timeout}),
    page.goto(url, {timeout}),
  ]);
  // Trial checks visibility, enabled state, hit testing and layout stability.
  // Real clicks and all subsequent assertions keep their shorter timeouts.
  await control.click({trial: true, timeout});
}
