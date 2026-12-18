// Protocols: global on/off, ports and their status.
import { api, enc } from '../api.js';
import { el, badge, button, field, input, checkbox, panel, flash } from '../dom.js';

const describe = {
  ftp: 'FTP — file transfer with USER/PASS (passive mode).',
  tftp: 'TFTP — read-only network boot from the boot share; no password.',
  s3: 'S3 — buckets are shares; sign with the user\'s S3 key pair.',
  webdav: 'WebDAV — mount shares as network drives (HTTP Basic).',
};

function statusLine(p) {
  if (p.state === 'running') return badge('running on port ' + p.port, 'active');
  if (p.state === 'error') return el('span', {}, badge('error', 'disabled'), ' ', p.error);
  return badge(p.enabled ? p.state : 'off');
}

function protocolPanel(p, reload) {
  const enabled = checkbox('Enabled', p.enabled);
  const port = input('number', p.port, { min: 1, max: 65535 });
  const extra = {};
  const fields = [field('Port', port)];
  if (p.protocol === 'ftp') {
    extra.passive_min = input('number', p.passive_min);
    extra.passive_max = input('number', p.passive_max);
    extra.public_host = input('text', p.public_host, { placeholder: 'the board\'s address, when behind NAT' });
    fields.push(field('Passive ports from', extra.passive_min), field('Passive ports to', extra.passive_max),
      field('Public address', extra.public_host, 'Optional: the IPv4 address passive replies advertise.'));
  }
  if (p.protocol === 's3') {
    extra.region = input('text', p.region);
    fields.push(field('Region', extra.region));
  }
  const save = async () => {
    const body = { enabled: enabled.box.checked, port: Number(port.value), passive_min: 0, passive_max: 0, public_host: '', region: '' };
    for (const [k, i] of Object.entries(extra)) body[k] = i.type === 'number' ? Number(i.value) : i.value.trim();
    try { await api('PUT', '/api/protocols/' + enc(p.protocol), body); flash('success', p.protocol.toUpperCase() + ' saved.'); reload(); } catch (err) { flash('error', err.message); }
  };
  return panel(p.protocol.toUpperCase(), el('p', { class: 'form-hint', text: describe[p.protocol] || '' }),
    el('div', { class: 'form-group' }, statusLine(p)), el('div', { class: 'form-group' }, enabled.label),
    el('div', { class: 'grid-2' }, fields), button('Save', save, { kind: 'primary', small: false }));
}

export default {
  id: 'protocols',
  title: 'Protocols',
  admin: true,
  async render(ctx) {
    const reload = () => this.render(ctx);
    const { protocols } = await api('GET', '/api/protocols');
    ctx.content.replaceChildren(
      el('p', { class: 'form-hint', text: 'A protocol must be enabled here and on a share. HTTP (this panel) is always on.' }),
      ...protocols.map((p) => protocolPanel(p, reload)));
  },
};
