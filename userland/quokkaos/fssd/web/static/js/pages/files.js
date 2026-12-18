// Files: browsing the shares granted to the user, with uploads.
import { api, enc, fileURL, pageURL } from '../api.js';
import { el, table, button, input, panel, flash, modal, confirmAction, field, formatBytes, formatDate, icon, query } from '../dom.js';
import { upload } from '../uploader.js';

const MEDIA = /\.(mp4|m4v|webm|mkv|mov|ogv|mp3|m4a|aac|ogg|oga|opus|wav|flac|jpe?g|png|gif|webp|avif|bmp|txt)$/i;

const join = (dir, name) => (dir ? dir + '/' + name : name);

function crumbs(share, path, go) {
  const parts = path ? path.split('/') : [];
  const nodes = [button(share, () => go(''), { iconName: 'folder' })];
  parts.forEach((p, i) => nodes.push(el('span', { text: '/' }), el('button', { type: 'button', text: p, onclick: () => go(parts.slice(0, i + 1).join('/')) })));
  return el('div', { class: 'crumbs' }, nodes);
}

function rename(share, path, entry, reload) {
  const to = input('text', entry.name);
  modal('Rename ' + entry.name, field('New name', to), [['Cancel', 'secondary', null], ['Rename', 'primary', async () => {
    try { await api('POST', '/api/files/' + enc(share) + '/rename', { from: join(path, entry.name), to: join(path, to.value.trim()) }); reload(); } catch (err) { flash('error', err.message); return false; }
    return true;
  }]]);
}

function entryActions(share, path, e, write, reload) {
  const full = join(path, e.name);
  const acts = [];
  if (!e.dir) {
    acts.push(el('a', { class: 'btn btn-secondary btn-sm', href: fileURL(share, full) + '?download=1' }, icon('download'), 'Download'));
    if (MEDIA.test(e.name)) acts.push(el('a', { class: 'btn btn-secondary btn-sm', href: pageURL('/watch', { share, path: full }) }, icon('play'), 'View'));
  }
  if (write) {
    acts.push(button('Rename', () => rename(share, path, e, reload), { iconName: 'pencil' }),
      button('Delete', () => confirmAction('Delete ' + e.name, e.dir ? 'The folder and everything in it is deleted.' : 'The file is deleted.', 'Delete', async () => {
        try { await api('POST', '/api/files/' + enc(share) + '/delete', { path: full }); reload(); } catch (err) { flash('error', err.message); }
      }), { kind: 'danger', iconName: 'trash' }));
  }
  return el('div', { class: 'table-actions' }, acts);
}

function nameCell(share, path, e, go) {
  if (e.dir) return el('button', { type: 'button', class: 'entry-name', onclick: () => go(join(path, e.name)) }, icon('folder'), e.name);
  return el('a', { class: 'entry-name', href: fileURL(share, join(path, e.name)) }, icon('file-text'), e.name);
}

/** uploadFiles sends the chosen files one after another, with progress bars. */
async function uploadFiles(share, path, list, area, reload) {
  for (const file of list) {
    const bar = el('div', { class: 'progress__bar' });
    const label = el('span', { text: file.name + ' — 0%' });
    area.append(el('div', { class: 'upload-item' }, label, el('div', { class: 'progress' }, bar)));
    try {
      await upload(share, join(path, file.name), file, (f) => {
        bar.style.width = Math.round(f * 100) + '%';
        label.textContent = file.name + ' — ' + Math.round(f * 100) + '%';
      });
    } catch (err) {
      label.textContent = file.name + ' — failed: ' + err.message;
    }
  }
  reload();
}

function toolbar(share, path, area, reload) {
  const picker = el('input', { type: 'file', multiple: true, class: 'hidden' });
  picker.addEventListener('change', () => uploadFiles(share, path, [...picker.files], area, reload));
  const mkdir = () => {
    const n = input('text', '');
    modal('New folder', field('Name', n), [['Cancel', 'secondary', null], ['Create', 'primary', async () => {
      try { await api('POST', '/api/files/' + enc(share) + '/mkdir', { path: join(path, n.value.trim()) }); reload(); } catch (err) { flash('error', err.message); return false; }
      return true;
    }]]);
  };
  return [picker, button('Upload', () => picker.click(), { kind: 'primary', iconName: 'upload' }), button('New folder', mkdir, { iconName: 'folder-plus' })];
}

async function browse(ctx, share, path) {
  const go = (p) => { history.pushState(null, '', pageURL('/files', { share, path: p })); browse(ctx, share, p).catch((e) => flash('error', e.message)); };
  const reload = () => browse(ctx, share, path).catch((e) => flash('error', e.message));
  const l = await api('GET', '/api/files/' + enc(share) + '?path=' + enc(path));
  const write = l.perm === 'write';
  const area = el('div', {});
  ctx.setTitle('Files — ' + share);
  ctx.actions.replaceChildren(...(write ? toolbar(share, l.path, area, reload) : []));
  const rows = l.entries.map((e) => [nameCell(share, l.path, e, go), e.dir ? '—' : formatBytes(e.size), formatDate(e.mod_time), entryActions(share, l.path, e, write, reload)]);
  ctx.content.replaceChildren(crumbs(share, l.path, go), area,
    rows.length ? table(['Name', 'Size', 'Modified', ''], rows) : panel('', el('p', { class: 'muted', text: 'This folder is empty.' })));
}

async function shareList(ctx) {
  const { shares } = await api('GET', '/api/files');
  ctx.actions.replaceChildren();
  ctx.content.replaceChildren(shares.length
    ? table(['Share', 'Access'], shares.map((s) => [el('a', { href: pageURL('/files', { share: s.name }), text: s.name }), s.perm]))
    : panel('', el('p', { class: 'muted', text: 'No share has been granted to you over HTTP yet.' })));
}

export default {
  id: 'files',
  title: 'Files',
  async render(ctx) {
    window.addEventListener('popstate', () => this.render(ctx).catch((e) => flash('error', e.message)), { once: true });
    const share = query('share');
    if (!share) return shareList(ctx);
    return browse(ctx, share, query('path'));
  },
};
