// Follows a media query.
export function media(query: string): () => boolean {
  const list = matchMedia(query);
  let on = $state.raw(list.matches);
  list.addEventListener('change', () => { on = list.matches; });
  return () => on;
}
