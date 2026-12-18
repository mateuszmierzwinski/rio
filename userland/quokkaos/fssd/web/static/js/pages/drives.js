// Drives: mounting, unmounting, mounting at start.
import { api, enc } from '../api.js';
import { el, table, badge, button, checkbox, flash, formatBytes, panel } from '../dom.js';

async function act(fn, done) {
  try { await fn(); flash('success', done); } catch (err) { flash('error', err.message); }
}

function stateCell(d) {
  if (!d.mounted) return badge('not mounted');
  return [badge(d.read_only ? 'read-only' : 'read-write', d.read_only ? 'warn' : 'active'), el('div', { class: 'mono', text: d.mount_point })];
}

function actionsCell(d, reload) {
  const id = enc(d.id);
  if (d.root) return el('span', { class: 'muted', text: 'system drive' });
  if (d.mounted) {
    return button('Unmount', () => act(() => api('POST', '/api/drives/' + id + '/unmount'), d.name + ' unmounted.').then(reload), { kind: 'danger' });
  }
  return el('div', { class: 'table-actions' },
    button('Mount', () => act(() => api('POST', '/api/drives/' + id + '/mount', { read_only: false }), d.name + ' mounted.').then(reload), { kind: 'primary' }),
    button('Mount read-only', () => act(() => api('POST', '/api/drives/' + id + '/mount', { read_only: true }), d.name + ' mounted read-only.').then(reload)));
}

function automountCell(d) {
  const ro = checkbox('read-only', d.auto_read_only);
  const save = () => act(() => api('PUT', '/api/drives/' + enc(d.id) + '/automount',
    { automount: auto.box.checked, read_only: ro.box.checked }), 'Saved.');
  const auto = checkbox('at start', d.automount, save);
  ro.box.addEventListener('change', save);
  return el('div', { class: 'checks' }, auto.label, ro.label);
}

export default {
  id: 'drives',
  title: 'Drives',
  admin: true,
  async render(ctx) {
    const reload = () => this.render(ctx);
    const { drives } = await api('GET', '/api/drives');
    const rows = drives.map((d) => [el('strong', { text: d.name }), d.label || '—', d.fstype, formatBytes(d.bytes),
      stateCell(d), automountCell(d), actionsCell(d, reload)]);
    ctx.content.replaceChildren(
      el('p', { class: 'form-hint', text: 'Boot partitions are not listed. Drives mount under /volumes, named after their label.' }),
      drives.length ? table(['Drive', 'Label', 'Filesystem', 'Size', 'State', 'Mount', ''], rows)
        : panel('', el('p', { class: 'muted', text: 'No drives found.' })));
  },
};
