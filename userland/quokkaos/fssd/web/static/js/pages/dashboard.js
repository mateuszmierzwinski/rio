// The start page.
import { api, pageURL } from '../api.js';
import { el, table, badge, panel, formatBytes } from '../dom.js';

function card(value, label) {
  return el('div', { class: 'stat-card' }, el('div', { class: 'stat-card__value', text: value }),
    el('div', { class: 'stat-card__label', text: label }));
}

function stateBadge(p) {
  if (!p.enabled) return badge('off');
  if (p.state === 'running') return badge('running', 'active');
  if (p.state === 'error') return badge('error', 'disabled');
  return badge(p.state, 'warn');
}

function adminView(d) {
  const mounted = d.drives.filter((x) => x.mounted).length;
  const running = d.protocols.filter((p) => p.state === 'running').length;
  return [
    el('div', { class: 'stat-cards' }, card(mounted + ' / ' + d.drives.length, 'drives mounted'),
      card(d.share_count, 'shares'), card(running + ' / ' + d.protocols.length, 'protocols running'),
      card(d.my_shares.length, 'shares you can open')),
    panel('Drives', table(['Drive', 'Label', 'Size', 'Mounted at'], d.drives.map((x) =>
      [x.name, x.label || '—', formatBytes(x.bytes), x.mounted ? x.mount_point : 'not mounted']))),
    panel('Protocols', table(['Protocol', 'Port', 'State'], d.protocols.map((p) =>
      [p.protocol.toUpperCase(), String(p.port), [stateBadge(p), p.error ? el('span', { class: 'muted', text: ' ' + p.error }) : null]]))),
  ];
}

function mySharesPanel(d) {
  if (d.my_shares.length === 0) return panel('Your shares', el('p', { class: 'muted', text: 'No share has been granted to you over HTTP yet.' }));
  return panel('Your shares', table(['Share', 'Access'], d.my_shares.map((s) =>
    [el('a', { href: pageURL('/files', { share: s.name }), text: s.name }), s.perm])));
}

export default {
  id: 'dashboard',
  title: 'Dashboard',
  async render(ctx) {
    const d = await api('GET', '/api/dashboard');
    ctx.content.replaceChildren(...(d.admin ? adminView(d) : []), mySharesPanel(d));
  },
};
