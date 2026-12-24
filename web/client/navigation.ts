// A tab may remember its workspace while signed in. Never persist note names
// in shared browser storage, or let a late save repopulate them after locking.
function clearNavigation(store: Storage) {
  for (const key of Object.keys(store))
    if (key === 'vesper:last' || key.startsWith('vesper:workspace:')) store.removeItem(key)
}

// Remove metadata written by earlier clients, even on the signed-out page.
try { clearNavigation(localStorage) } catch { /* Storage is optional. */ }

export function forgetNavigation() {
  try { clearNavigation(sessionStorage) } catch { /* Storage is optional. */ }
}
export function stored(key: string) {
  try { return JSON.parse(sessionStorage.getItem('vesper:' + key) ?? 'null') } catch { return null }
}
export function remember(key: string, value: unknown) {
  if (document.body.hasAttribute('data-private')) return
  try { sessionStorage.setItem('vesper:' + key, JSON.stringify(value)) } catch { /* Storage is optional. */ }
}
