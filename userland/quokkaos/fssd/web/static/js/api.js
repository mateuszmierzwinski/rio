// api.js — the panel's JSON API. Every request carries X-FSSD: 1 (the
// server refuses a state-changing request without it: CSRF).

/** api sends one request and answers the decoded JSON, or throws the
 *  server's error sentence. A lost session goes back to sign-in. */
export async function api(method, url, body) {
  const opts = { method, credentials: 'same-origin', headers: { 'X-FSSD': '1' } };
  if (body !== undefined) {
    opts.headers['Content-Type'] = 'application/json';
    opts.body = JSON.stringify(body);
  }
  const r = await fetch(url, opts);
  let data = null;
  try { data = await r.json(); } catch { data = null; }
  if (r.status === 401 && !url.startsWith('/api/session') && !url.startsWith('/api/setup')) {
    location.assign('/login');
  }
  if (!r.ok) throw new Error(data && data.error ? data.error : 'Request failed (' + r.status + ')');
  return data;
}

/** enc is a URL path segment. */
export const enc = (s) => encodeURIComponent(s);

/** fileURL is where a file of a share is downloaded from. */
export function fileURL(share, path) {
  return '/files/' + enc(share) + '/' + path.split('/').filter(Boolean).map(enc).join('/');
}

/** pageURL is a panel page with query parameters. */
export function pageURL(page, params) {
  const q = new URLSearchParams(params).toString();
  return page + (q ? '?' + q : '');
}
