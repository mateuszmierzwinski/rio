// Watch: playing a video or a sound, or showing a picture, from a share.
import { fileURL, pageURL } from '../api.js';
import { el, icon, panel, query } from '../dom.js';

const VIDEO = /\.(mp4|m4v|webm|mkv|mov|ogv)$/i;
const AUDIO = /\.(mp3|m4a|aac|ogg|oga|opus|wav|flac)$/i;
const IMAGE = /\.(jpe?g|png|gif|webp|avif|bmp)$/i;

function player(src, name) {
  if (VIDEO.test(name)) return el('video', { class: 'viewer', controls: true, preload: 'metadata', src });
  if (AUDIO.test(name)) return el('audio', { controls: true, preload: 'metadata', src });
  if (IMAGE.test(name)) return el('img', { class: 'viewer', alt: name, src });
  return el('p', { class: 'muted', text: 'This file cannot be shown here; download it instead.' });
}

export default {
  id: 'files',
  title: 'View',
  async render(ctx) {
    const share = query('share');
    const path = query('path');
    const name = path.split('/').pop();
    const dir = path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '';
    const src = fileURL(share, path);
    ctx.setTitle(name || 'View');
    ctx.actions.replaceChildren(
      el('a', { class: 'btn btn-secondary btn-sm', href: pageURL('/files', { share, path: dir }) }, icon('folder'), 'Back to the folder'),
      el('a', { class: 'btn btn-secondary btn-sm', href: src + '?download=1' }, icon('download'), 'Download'));
    const media = player(src, name);
    media.addEventListener('error', () => media.replaceWith(el('p', { class: 'flash flash--error', text: 'The browser cannot play this file (or you may not open it).' })));
    ctx.content.replaceChildren(panel('', el('div', { class: 'viewer-wrap' }, media), el('p', { class: 'mono', text: share + ' / ' + path })));
  },
};
