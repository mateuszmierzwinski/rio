// dom.js — building the page from data. Everything the server sends is
// put on the page as text (textContent, attributes), never parsed as HTML.

const SVG_NS = 'http://www.w3.org/2000/svg';

/** el builds an element: props set attributes (class, text, on<event>, dataset). */
export function el(tag, props = {}, ...children) {
  const n = document.createElement(tag);
  for (const [k, v] of Object.entries(props)) {
    if (v === undefined || v === null || v === false) continue;
    if (k === 'class') n.className = v;
    else if (k === 'text') n.textContent = String(v);
    else if (k.startsWith('on')) n.addEventListener(k.slice(2), v);
    else if (k === 'dataset') Object.assign(n.dataset, v);
    else if (v === true) n.setAttribute(k, '');
    else n.setAttribute(k, String(v));
  }
  return append(n, children);
}

/** append adds children (nodes, or anything else as text). */
export function append(n, children) {
  for (const c of children.flat()) {
    if (c === null || c === undefined || c === false) continue;
    n.append(c instanceof Node ? c : document.createTextNode(String(c)));
  }
  return n;
}

/** icon is a sprite icon. */
export function icon(name) {
  const svg = document.createElementNS(SVG_NS, 'svg');
  svg.setAttribute('class', 'icon');
  svg.setAttribute('aria-hidden', 'true');
  const use = document.createElementNS(SVG_NS, 'use');
  use.setAttribute('href', '/static/img/icons.svg#' + name);
  svg.append(use);
  return svg;
}

/** button is a themed button. */
export function button(label, onclick, { kind = 'secondary', small = true, iconName = null, type = 'button' } = {}) {
  const cls = 'btn btn-' + kind + (small ? ' btn-sm' : '');
  return el('button', { type, class: cls, onclick }, iconName ? icon(iconName) : null, label);
}

/** field is a labelled form control with an optional hint. */
export function field(label, control, hint) {
  const id = control.id || ('f' + Math.random().toString(36).slice(2));
  control.id = id;
  return el('div', { class: 'form-group' }, el('label', { for: id, text: label }), control,
    hint ? el('div', { class: 'form-hint', text: hint }) : null);
}

/** input is a text-like input. */
export function input(type, value = '', props = {}) {
  const i = el('input', { type, ...props });
  i.value = value;
  return i;
}

/** checkbox is a labelled checkbox. */
export function checkbox(label, checked, onchange) {
  const c = el('input', { type: 'checkbox', onchange });
  c.checked = !!checked;
  return { box: c, label: el('label', {}, c, label) };
}

/** select is a <select> of [value, label] options. */
export function select(options, value) {
  const s = el('select', {});
  for (const [v, label] of options) s.append(el('option', { value: v, text: label }));
  s.value = value;
  return s;
}

/** table is an admin table of header names and rows of cells. */
export function table(headers, rows) {
  return el('table', { class: 'admin-table' },
    el('thead', {}, el('tr', {}, headers.map((h) => el('th', { text: h })))),
    el('tbody', {}, rows.map((r) => el('tr', {}, r.map((c) => el('td', {}, c))))));
}

/** panel is a form panel with a title. */
export function panel(title, ...children) {
  return el('div', { class: 'form-panel' }, title ? el('h2', { class: 'form-panel__title', text: title }) : null, ...children);
}

/** badge is a status badge (active, warn, disabled or plain). */
export function badge(text, kind = '') {
  return el('span', { class: 'status-badge' + (kind ? ' status-badge--' + kind : ''), text });
}

/** flash shows a message above the page. */
export function flash(kind, text) {
  const box = document.getElementById('flash');
  if (!box) return;
  box.replaceChildren(el('div', { class: 'flash flash--' + kind, role: kind === 'error' ? 'alert' : 'status', text }));
  if (kind === 'success') setTimeout(() => box.replaceChildren(), 4000);
}

/** clearFlash removes it. */
export function clearFlash() {
  const box = document.getElementById('flash');
  if (box) box.replaceChildren();
}

/** formatBytes is a size for people. */
export function formatBytes(n) {
  if (!Number.isFinite(n)) return '';
  const units = ['B', 'KB', 'MB', 'GB', 'TB'];
  let i = 0;
  while (n >= 1024 && i < units.length - 1) { n /= 1024; i++; }
  return (i === 0 ? n : n.toFixed(1)) + ' ' + units[i];
}

/** formatDate is a timestamp for people. */
export function formatDate(s) {
  const d = new Date(s);
  return Number.isNaN(d.getTime()) || d.getFullYear() < 1980 ? '' : d.toLocaleString();
}

/** modal opens a dialog; buttons are [label, kind, handler] where a handler
 *  returning false keeps the dialog open. Answers the close function. */
export function modal(title, body, buttons = [['Close', 'secondary', null]]) {
  const close = () => overlay.remove();
  const foot = el('div', { class: 'modal-footer' });
  for (const [label, kind, handler] of buttons) {
    foot.append(button(label, async () => {
      if (handler && (await handler()) === false) return;
      close();
    }, { kind }));
  }
  const overlay = el('div', { class: 'modal-overlay' },
    el('div', { class: 'modal-window', role: 'dialog', 'aria-modal': 'true', 'aria-label': title },
      el('div', { class: 'modal-header' }, el('h2', { class: 'modal-title', text: title }),
        el('button', { type: 'button', class: 'modal-close-btn', 'aria-label': 'Close', onclick: close, text: '×' })),
      el('div', { class: 'modal-content' }, body), foot));
  document.body.append(overlay);
  return close;
}

/** confirmAction asks before doing something that cannot be undone. */
export function confirmAction(title, text, label, action) {
  modal(title, el('p', { text }), [['Cancel', 'secondary', null], [label, 'danger', action]]);
}

/** secretBox shows a one-time S3 key pair. */
export function secretBox(s3) {
  return el('div', { class: 'secret-box' },
    el('strong', { text: 'Copy the S3 secret now: it is shown only this once.' }),
    el('dl', {}, el('dt', { text: 'Access key' }), el('dd', { text: s3.access_key }),
      el('dt', { text: 'Secret key' }), el('dd', { text: s3.secret })));
}

/** query is a URL query parameter of the current page. */
export function query(name) {
  return new URLSearchParams(location.search).get(name) || '';
}
