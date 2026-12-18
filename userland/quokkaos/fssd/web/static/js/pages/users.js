// Users: accounts, administrators, passwords and S3 keys.
import { api, enc } from '../api.js';
import { el, table, badge, button, field, input, checkbox, panel, flash, modal, confirmAction, secretBox, formatDate } from '../dom.js';

function showSecret(title, s3) {
  modal(title, secretBox(s3), [['I have copied it', 'primary', null]]);
}

function resetPassword(u) {
  const pw = input('password', '', { autocomplete: 'new-password' });
  modal('Reset the password of ' + u.name, field('New password', pw, 'The user is signed out everywhere.'), [
    ['Cancel', 'secondary', null],
    ['Reset', 'primary', async () => {
      try { await api('PUT', '/api/users/' + enc(u.name) + '/password', { password: pw.value }); flash('success', 'Password reset.'); } catch (err) { flash('error', err.message); return false; }
      return true;
    }],
  ]);
}

function actions(u, reload) {
  const name = enc(u.name);
  return el('div', { class: 'table-actions' },
    button(u.admin ? 'Revoke admin' : 'Make admin', async () => {
      try { await api('PATCH', '/api/users/' + name, { admin: !u.admin }); reload(); } catch (err) { flash('error', err.message); }
    }),
    button('Reset password', () => resetPassword(u), { iconName: 'key' }),
    button('New S3 key', () => confirmAction('New S3 key for ' + u.name, 'The old key stops working at once.', 'Rotate', async () => {
      try { showSecret('New S3 key for ' + u.name, await api('POST', '/api/users/' + name + '/s3')); reload(); } catch (err) { flash('error', err.message); }
    })),
    button('Delete', () => confirmAction('Delete ' + u.name, 'The user and their grants are removed.', 'Delete', async () => {
      try { await api('DELETE', '/api/users/' + name); reload(); } catch (err) { flash('error', err.message); }
    }), { kind: 'danger', iconName: 'trash' }));
}

function createForm(reload) {
  const name = input('text', '', { autocomplete: 'off' });
  const pw = input('password', '', { autocomplete: 'new-password' });
  const admin = checkbox('Administrator', false);
  const create = async () => {
    try {
      const r = await api('POST', '/api/users', { name: name.value.trim(), password: pw.value, admin: admin.box.checked });
      name.value = pw.value = '';
      showSecret('S3 key for ' + r.user.name, r.s3);
      reload();
    } catch (err) { flash('error', err.message); }
  };
  return panel('New user', el('div', { class: 'grid-2' },
    field('User name', name, 'Lowercase letters, digits, ".", "_" and "-"; starts with a letter.'),
    field('Password', pw, '8 to 72 characters.')),
  el('div', { class: 'form-group' }, admin.label), button('Create user', create, { kind: 'primary', small: false, iconName: 'plus' }));
}

export default {
  id: 'users',
  title: 'Users',
  admin: true,
  async render(ctx) {
    const reload = () => this.render(ctx);
    const { users } = await api('GET', '/api/users');
    const rows = users.map((u) => [el('strong', { text: u.name }), u.admin ? badge('administrator', 'active') : badge('user'),
      el('span', { class: 'mono', text: u.s3_access_key }), formatDate(u.created), actions(u, reload)]);
    ctx.content.replaceChildren(createForm(reload),
      el('p', { class: 'form-hint', text: 'Administrators manage fssd; they see a share\'s files only when granted, like anyone else.' }),
      table(['Name', 'Role', 'S3 access key', 'Created', ''], rows));
  },
};
