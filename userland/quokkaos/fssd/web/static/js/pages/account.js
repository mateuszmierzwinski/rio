// Account: changing one's own password.
import { api } from '../api.js';
import { el, field, input, button, panel, flash } from '../dom.js';

export default {
  id: 'account',
  title: 'Account',
  async render(ctx) {
    const current = input('password', '', { autocomplete: 'current-password' });
    const next = input('password', '', { autocomplete: 'new-password' });
    const again = input('password', '', { autocomplete: 'new-password' });
    const save = async () => {
      if (next.value !== again.value) return flash('error', 'The two new passwords differ.');
      try {
        await api('PUT', '/api/account/password', { current: current.value, new: next.value });
        current.value = next.value = again.value = '';
        flash('success', 'Password changed. Your other sessions were signed out.');
      } catch (err) { flash('error', err.message); }
    };
    ctx.content.replaceChildren(panel('Change password',
      el('p', { class: 'form-hint', text: 'Signed in as ' + ctx.me.user + '. The password is used by the panel, FTP and WebDAV.' }),
      field('Current password', current), field('New password', next, '8 to 72 characters.'),
      field('Repeat the new password', again), button('Change password', save, { kind: 'primary', small: false })));
  },
};
