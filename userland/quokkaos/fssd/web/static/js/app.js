// app.js — the panel shell: who is signed in, the navigation, and the page
// for the current address.
import { api } from './api.js';
import { flash } from './dom.js';
import dashboard from './pages/dashboard.js';
import drives from './pages/drives.js';
import shares from './pages/shares.js';
import users from './pages/users.js';
import protocols from './pages/protocols.js';
import files from './pages/files.js';
import account from './pages/account.js';
import watch from './pages/watch.js';

const pages = {
  '/': dashboard, '/drives': drives, '/shares': shares, '/users': users,
  '/protocols': protocols, '/files': files, '/account': account, '/watch': watch,
};

/** shell prepares the frame around the page for the signed-in user. */
function shell(me, page) {
  document.getElementById('whoami').textContent = me.user + (me.admin ? ' (administrator)' : '');
  for (const n of document.querySelectorAll('.admin-only')) n.classList.toggle('hidden', !me.admin);
  for (const a of document.querySelectorAll('.admin-nav a')) {
    const on = a.dataset.page === page.id;
    a.classList.toggle('active', on);
    if (on) a.setAttribute('aria-current', 'page'); else a.removeAttribute('aria-current');
  }
  document.getElementById('logout').addEventListener('click', async () => {
    try { await api('DELETE', '/api/session'); } finally { location.assign('/login'); }
  });
}

/** setTitle names the page in the header, the breadcrumb and the tab. */
function setTitle(title) {
  document.getElementById('page-title').textContent = title;
  document.getElementById('crumb-title').textContent = title;
  document.title = title + ' — fssd · QuokkaOS';
}

async function main() {
  const page = pages[location.pathname] || dashboard;
  const me = await api('GET', '/api/session');
  shell(me, page);
  setTitle(page.title);
  const ctx = {
    me, setTitle,
    content: document.getElementById('content'),
    actions: document.getElementById('page-actions'),
  };
  if (page.admin && !me.admin) {
    flash('error', 'This page is for administrators.');
    return;
  }
  await page.render(ctx);
}

main().catch((err) => flash('error', err.message));
