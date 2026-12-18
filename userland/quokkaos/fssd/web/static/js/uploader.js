// uploader.js — resumable chunked uploads. A file is sent in the chunks the
// server asks for; a chunk that fails is retried, and an upload interrupted
// by a reload resumes where it stopped (the id is remembered per file).

const RETRIES = 4;

/** storageKey names one file's upload in localStorage. */
function storageKey(share, path, file) {
  return 'fssd.upload:' + share + ':' + path + ':' + file.size + ':' + file.lastModified;
}

function remember(key, id) {
  try { localStorage.setItem(key, id); } catch { /* storage unavailable: no resume */ }
}

function recall(key) {
  try { return localStorage.getItem(key); } catch { return null; }
}

function forget(key) {
  try { localStorage.removeItem(key); } catch { /* nothing to do */ }
}

async function call(method, url, body, headers = {}) {
  const r = await fetch(url, { method, credentials: 'same-origin', headers: { 'X-FSSD': '1', ...headers }, body });
  let data = null;
  try { data = await r.json(); } catch { data = null; }
  if (!r.ok) throw Object.assign(new Error(data && data.error ? data.error : 'Upload failed (' + r.status + ')'), { status: r.status });
  return data;
}

/** begin resumes a remembered upload of this file or starts a new one. */
async function begin(share, path, file, key) {
  const id = recall(key);
  if (id) {
    try { return await call('GET', '/api/uploads/' + encodeURIComponent(id)); } catch { forget(key); }
  }
  const st = await call('POST', '/api/uploads', JSON.stringify({ share, path, size: file.size }), { 'Content-Type': 'application/json' });
  remember(key, st.id);
  return st;
}

/** received reports whether byte offset start already arrived. */
function received(st, start) {
  return st.ranges.some((r) => start >= r.start && start <= r.end);
}

/** sendChunk sends one chunk, retrying with a growing pause. */
async function sendChunk(st, start, file) {
  const end = Math.min(start + st.chunk_size, file.size) - 1;
  for (let attempt = 0; ; attempt++) {
    try {
      return await call('PUT', '/api/uploads/' + encodeURIComponent(st.id), file.slice(start, end + 1),
        { 'Content-Range': 'bytes ' + start + '-' + end + '/' + file.size });
    } catch (err) {
      if (attempt >= RETRIES || (err.status && err.status < 500 && err.status !== 429)) throw err;
      await new Promise((ok) => setTimeout(ok, 500 * 2 ** attempt));
    }
  }
}

/** upload sends file to share/path, reporting progress as a 0..1 fraction. */
export async function upload(share, path, file, onProgress) {
  const key = storageKey(share, path, file);
  let st = await begin(share, path, file, key);
  onProgress(file.size ? st.received / file.size : 0);
  for (let start = 0; start < file.size; start += st.chunk_size) {
    if (received(st, start)) continue;
    st = await sendChunk(st, start, file);
    onProgress(st.received / file.size);
  }
  await call('POST', '/api/uploads/' + encodeURIComponent(st.id) + '/complete');
  forget(key);
  onProgress(1);
}
