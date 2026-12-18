// Shares: a directory on a drive, its protocols and its users' grants.
import { api, enc } from '../api.js';
import { el, table, badge, button, field, input, select, checkbox, panel, flash, modal, confirmAction } from '../dom.js';

const PROTOCOLS = ['http', 'ftp', 'tftp', 's3', 'webdav'];

/** dirPicker browses a drive's directories into the path input. */
function dirPicker(driveSel, pathInput) {
  const box = el('div', { class: 'form-panel hidden' });
  const show = async (path) => {
    try {
      const { dirs } = await api('GET', '/api/drives/' + enc(driveSel.value) + '/dirs?path=' + enc(path));
      const up = path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '';
      box.replaceChildren(el('div', { class: 'crumbs' }, el('span', { text: '/' + path })),
        el('div', { class: 'table-actions' },
          path ? button('.. up', () => show(up)) : null,
          ...dirs.map((d) => button(d, () => show(path ? path + '/' + d : d), { iconName: 'folder' }))),
        el('div', { class: 'row' }, button('Use this directory', () => { pathInput.value = path; box.classList.add('hidden'); }, { kind: 'primary' })));
      box.classList.remove('hidden');
    } catch (err) { flash('error', err.message); }
  };
  return { box, open: () => show(pathInput.value.replace(/^\/+|\/+$/g, '')) };
}

/** grantsTable is a none/read/write choice per user. */
function grantsTable(users, grants) {
  const choices = {};
  const rows = users.map((u) => {
    choices[u.name] = select([['', 'no access'], ['read', 'read'], ['write', 'read and write']], grants[u.name] || '');
    return [el('strong', { text: u.name }), u.admin ? badge('administrator') : '', choices[u.name]];
  });
  const collect = () => Object.fromEntries(Object.entries(choices).filter(([, s]) => s.value).map(([n, s]) => [n, s.value]));
  return { node: table(['User', '', 'Access'], rows), collect };
}

/** shareForm opens the editor for a share (or a new one). */
function shareForm(share, drives, users, reload) {
  const s = share || { name: '', drive: drives[0] ? drives[0].id : '', path: '', protocols: ['http'], grants: {} };
  const name = input('text', s.name, { autocomplete: 'off' });
  const drive = select(drives.map((d) => [d.id, d.name + (d.label ? ' — ' + d.label : '') + (d.mounted ? '' : ' (not mounted)')]), s.drive);
  const path = input('text', s.path, { placeholder: 'the drive\'s top directory' });
  const picker = dirPicker(drive, path);
  const protos = Object.fromEntries(PROTOCOLS.map((p) => [p, checkbox(p.toUpperCase(), s.protocols.includes(p))]));
  const grants = grantsTable(users, s.grants);
  const body = el('div', {},
    field('Share name', name, 'Letters, digits, ".", "_" and "-". Lowercase suits S3 clients best.'),
    field('Drive', drive),
    field('Directory on the drive', path), button('Browse…', picker.open, { iconName: 'folder' }), picker.box,
    el('div', { class: 'form-group' }, el('label', { text: 'Protocols' }), el('div', { class: 'checks' }, Object.values(protos).map((c) => c.label))),
    el('div', { class: 'form-group' }, el('label', { text: 'Who may use it' }), grants.node,
      el('div', { class: 'form-hint', text: 'Administrators need a grant too.' })));
  const save = async () => {
    const req = { name: name.value.trim(), drive: drive.value, path: path.value.trim(),
      protocols: PROTOCOLS.filter((p) => protos[p].box.checked), grants: grants.collect() };
    try {
      await (share ? api('PUT', '/api/shares/' + enc(share.name), req) : api('POST', '/api/shares', req));
      flash('success', 'Share saved.');
      reload();
    } catch (err) { flash('error', err.message); return false; }
    return true;
  };
  modal(share ? 'Edit ' + share.name : 'New share', body, [['Cancel', 'secondary', null], ['Save', 'primary', save]]);
}

/** bootPanel chooses the share TFTP serves. */
function bootPanel(shares, boot) {
  const options = [['', 'none']].concat(shares.filter((s) => s.protocols.includes('tftp')).map((s) => [s.name, s.name]));
  const sel = select(options, boot);
  const save = async () => {
    try { await api('PUT', '/api/boot', { share: sel.value }); flash('success', 'Boot share saved.'); } catch (err) { flash('error', err.message); }
  };
  return panel('Network boot (TFTP)', field('Boot share', sel, 'TFTP serves this share read-only to any machine; only shares with TFTP are listed.'),
    button('Save', save, { kind: 'primary', small: false }));
}

function row(s, drives, users, reload) {
  const d = drives.find((x) => x.id === s.drive);
  return [el('strong', { text: s.name }), d ? d.name + (d.label ? ' (' + d.label + ')' : '') : s.drive,
    el('span', { class: 'mono', text: '/' + s.path }), s.protocols.map((p) => badge(p)),
    String(Object.keys(s.grants).length),
    el('div', { class: 'table-actions' },
      button('Edit', () => shareForm(s, drives, users, reload), { iconName: 'pencil' }),
      button('Delete', () => confirmAction('Delete ' + s.name, 'The share is removed; its files stay on the drive.', 'Delete', async () => {
        try { await api('DELETE', '/api/shares/' + enc(s.name)); reload(); } catch (err) { flash('error', err.message); }
      }), { kind: 'danger', iconName: 'trash' }))];
}

export default {
  id: 'shares',
  title: 'Shares',
  admin: true,
  async render(ctx) {
    const reload = () => this.render(ctx);
    const [{ shares, boot_share: boot }, { drives }, { users }] = await Promise.all(
      [api('GET', '/api/shares'), api('GET', '/api/drives'), api('GET', '/api/users')]);
    ctx.actions.replaceChildren(button('New share', () => shareForm(null, drives, users, reload), { kind: 'primary', iconName: 'plus' }));
    ctx.content.replaceChildren(
      shares.length ? table(['Name', 'Drive', 'Directory', 'Protocols', 'Users', ''], shares.map((s) => row(s, drives, users, reload)))
        : panel('', el('p', { class: 'muted', text: 'No shares yet. Mount a drive, then create a share on it.' })),
      bootPanel(shares, boot));
  },
};
