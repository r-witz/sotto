// Folders on the user's computer. Runs in the page, because only a page may ask for them.
//
// Chromium can remember a folder. In other browsers the user has to choose it again after a reload. The library knows its tracks by folder and name, so it
// then finds nothing new.
const STORE = 'folders';
const settled = (request) => new Promise((done, failed) => { request.onsuccess = () => done(request.result); request.onerror = () => failed(request.error); });
async function store(database, how, use) {
  const open = indexedDB.open(database, 1);
  open.onupgradeneeded = () => open.result.createObjectStore(STORE);
  const db = await settled(open);
  try { return await settled(use(db.transaction(STORE, how).objectStore(STORE))); } finally { db.close(); }
}

export const canRemember = 'showDirectoryPicker' in globalThis;

// Returns { name, handle }, or { name, files } with files as [path, File] pairs, or null when nothing was chosen. Call it from a click.
// every: also in Chromium, uses the dialog that leaves nothing out, whose folder cannot be remembered.
export async function pick(every = false) {
  if (canRemember && !every) {
    try { const handle = await showDirectoryPicker({ mode: 'read' }); return { name: handle.name, handle }; } catch (e) { if (e.name === 'AbortError') return null; throw e; }
  }
  const input = Object.assign(document.createElement('input'), { type: 'file', multiple: true, webkitdirectory: true });
  return new Promise((done) => {
    input.onchange = () => {
      const folder = fromList(input.files);
      input.value = ''; // the browser may keep the input for long, and with it all the files
      done(folder);
    };
    input.oncancel = () => done(null);
    input.click();
  });
}
// Takes the files of an <input type=file>: a folder, or single files on phones that cannot choose folders.
export function fromList(list) {
  const files = Array.from(list, (file) => [file.webkitRelativePath || file.name, file]);
  if (!files.length) return null;
  const top = files[0][0].split('/');
  return top.length > 1 ? { name: top[0], files: files.map(([path, file]) => [path.slice(top[0].length + 1), file]) } : { name: 'Files', files };
}
// The folders that were dropped on the page. Call it inside the drop event, because the browser forgets the files when the event is over.
export async function dropped(event) {
  const items = [...event.dataTransfer.items].filter((item) => item.kind === 'file');
  if (canRemember) {
    const handles = await Promise.all(items.map((item) => item.getAsFileSystemHandle()));
    return handles.filter((handle) => handle?.kind === 'directory').map((handle) => ({ name: handle.name, handle }));
  }
  const folders = items.map((item) => item.webkitGetAsEntry()).filter((entry) => entry?.isDirectory);
  return Promise.all(folders.map(async (folder) => {
    const files = [], walk = async (entry, path) => {
      if (entry.isFile) return void files.push([path, await new Promise((done, failed) => entry.file(done, failed))]);
      const reader = entry.createReader();
      for (let some; (some = await new Promise((done, failed) => reader.readEntries(done, failed))).length;) // a browser gives at most a hundred at a time
        await Promise.all(some.map((inner) => walk(inner, path ? path + '/' + inner.name : inner.name)));
    };
    await walk(folder, '');
    return { name: folder.name, files };
  }));
}

export class Remembered {
  constructor(database) { this.database = database; }
  async all() { return canRemember ? store(this.database, 'readonly', (s) => s.getAll()) : []; }
  // Without a handle, it forgets an older one: after a reload, that would bring back a folder in which Chromium leaves out files.
  async add({ name, handle }) { if (handle) await store(this.database, 'readwrite', (s) => s.put({ name, handle }, name)); else await this.remove(name); }
  async remove(name) { if (canRemember) await store(this.database, 'readwrite', (s) => s.delete(name)); }
  // Whether the folder may be read. With ask, the browser asks the user, which works only from a click.
  async allowed({ handle }, ask) {
    if (!handle.queryPermission) return true;
    return (await handle[ask ? 'requestPermission' : 'queryPermission']({ mode: 'read' })) === 'granted';
  }
}
