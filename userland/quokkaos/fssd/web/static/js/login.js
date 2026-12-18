// login.js — sign-in, and the first-run setup that creates the administrator.
import { api } from './api.js';
import { el, flash, secretBox, button } from './dom.js';

const $ = (id) => document.getElementById(id);

/** setupMode turns the form into "create the administrator". */
function setupMode() {
  $('title').textContent = 'Create the administrator';
  $('subtitle').textContent = 'fssd has no users yet. The account you create here administers the drives, shares and users.';
  $('confirm-group').classList.remove('hidden');
  $('password').setAttribute('autocomplete', 'new-password');
  $('submit').textContent = 'Create and sign in';
}

/** showCredentials replaces the form with the one-time S3 key pair. */
function showCredentials(s3) {
  $('form').classList.add('hidden');
  $('result').replaceChildren(secretBox(s3),
    el('p', { class: 'form-hint', text: 'S3 clients sign requests with this pair. You can rotate it later under Users.' }),
    button('Continue to the panel', () => location.assign('/'), { kind: 'primary', small: false }));
}

async function submitSetup(name, password) {
  if (password !== $('confirm').value) throw new Error('The two passwords differ.');
  const r = await api('POST', '/api/setup', { name, password });
  showCredentials(r.s3);
}

async function submitLogin(name, password) {
  await api('POST', '/api/session', { name, password });
  location.assign('/');
}

async function main() {
  const setup = location.pathname === '/setup';
  if (setup) setupMode();
  $('form').addEventListener('submit', async (ev) => {
    ev.preventDefault();
    const name = $('name').value.trim();
    const password = $('password').value;
    $('submit').disabled = true;
    try {
      await (setup ? submitSetup(name, password) : submitLogin(name, password));
    } catch (err) {
      flash('error', err.message);
    } finally {
      $('submit').disabled = false;
    }
  });
}

main();
