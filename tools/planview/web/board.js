// planview's board: cards are filtered, dragged between columns, opened, changed and added.
// Every change is a form sent to the server, which writes the plan; the page is then loaded again.
(function () {
  'use strict';
  const $ = function (id) { return document.getElementById(id); };
  const body = document.body;
  const csrf = body.dataset.csrf;
  const writable = body.dataset.writable === 'true';
  let busy = false; // a drag or an open dialog: the page is not reloaded under it
  let opened = null; // the card the dialog shows, as the server gave it

  function send(path, fields) {
    const form = new URLSearchParams();
    form.set('csrf', csrf);
    Object.keys(fields).forEach(function (k) { form.set(k, fields[k]); });
    return fetch(path, { method: 'POST', credentials: 'same-origin', body: form })
      .then(function (r) { return r.json().then(function (j) { return { ok: r.ok, answer: j }; }); })
      .then(function (r) {
        if (!r.ok) {
          throw new Error(r.answer.error || 'the server refused');
        }
        return r.answer;
      });
  }

  // ── filters, kept across reloads ──────────────────────────────────────
  const q = $('q'), track = $('track'), owner = $('owner');
  function applyFilters() {
    const words = q.value.toLowerCase().split(/\s+/).filter(Boolean);
    document.querySelectorAll('.card').forEach(function (c) {
      const text = c.dataset.text.toLowerCase();
      const shown = (!track.value || c.dataset.track === track.value) &&
        (!owner.value || c.dataset.owner === owner.value) &&
        words.every(function (w) { return text.includes(w); });
      c.classList.toggle('hidden', !shown);
    });
    try {
      globalThis.localStorage.setItem('board-filters', JSON.stringify({ q: q.value, track: track.value, owner: owner.value }));
    } catch (e) {
      console.debug('the filters are not kept (no storage here):', e.message);
    }
  }
  try {
    const kept = JSON.parse(globalThis.localStorage.getItem('board-filters') || '{}');
    q.value = kept.q || ''; track.value = kept.track || ''; owner.value = kept.owner || '';
  } catch (e) {
    console.debug('no filters were kept:', e.message);
  }
  [q, track, owner].forEach(function (el) { el.addEventListener('input', applyFilters); });
  applyFilters();

  // ── dragging a card onto a column ─────────────────────────────────────
  let dragged = null;
  document.querySelectorAll('.card').forEach(function (c) {
    c.addEventListener('dragstart', function (e) {
      dragged = c; busy = true; c.classList.add('dragging');
      e.dataTransfer.effectAllowed = 'move';
      e.dataTransfer.setData('text/plain', c.dataset.id);
    });
    c.addEventListener('dragend', function () {
      c.classList.remove('dragging'); dragged = null; busy = false;
      document.querySelectorAll('.column.over').forEach(function (col) { col.classList.remove('over'); });
    });
    c.addEventListener('click', function (e) { if (!e.target.closest('a')) openCard(c.dataset.id); });
  });
  document.querySelectorAll('.column').forEach(function (col) {
    col.addEventListener('dragover', function (e) { if (dragged) { e.preventDefault(); col.classList.add('over'); } });
    col.addEventListener('dragleave', function (e) { if (!col.contains(e.relatedTarget)) col.classList.remove('over'); });
    col.addEventListener('drop', function (e) {
      e.preventDefault();
      col.classList.remove('over');
      if (!dragged || dragged.closest('.column') === col) return;
      col.querySelector('.cards').prepend(dragged);
      send('board-move', { id: dragged.dataset.id, column: col.dataset.column })
        .then(function () { globalThis.location.reload(); })
        .catch(function (err) { globalThis.alert('Not moved: ' + err.message); globalThis.location.reload(); });
    });
  });

  // ── a card's details ──────────────────────────────────────────────────
  const dialog = $('card');
  function text(id, value) { $(id).textContent = value; }
  function fillNotes(notes) {
    const list = $('c-notes');
    list.textContent = '';
    (notes || []).slice().reverse().forEach(function (n) {
      const li = document.createElement('li'), m = /^(\d{4}-\d{2}-\d{2}): ([\s\S]*)$/.exec(n);
      if (m) { const t = document.createElement('time'); t.textContent = m[1]; li.appendChild(t); }
      li.appendChild(document.createTextNode(m ? m[2] : n));
      list.appendChild(li);
    });
    if (!list.firstChild) { const none = document.createElement('li'); none.textContent = 'No notes yet.'; list.appendChild(none); }
  }
  function fill(card) {
    opened = card;
    text('c-id', card.id); text('c-kind', card.kind === 'gate' ? 'gate' : card.status);
    $('c-title').value = card.title; $('c-done-when').value = card.done_when || '';
    $('c-column').value = card.column || 'todo'; $('c-owner').value = card.owner; $('c-size').value = card.size || '';
    text('c-dates', [card.started && 'started ' + card.started, card.finished && 'finished ' + card.finished].filter(Boolean).join(' · '));
    text('c-deps', (card.depends_on || []).join(', ') || 'nothing');
    text('c-evidence', card.evidence || 'none yet');
    $('c-review').setAttribute('href', 'review?row=' + encodeURIComponent(card.id));
    $('c-note').value = ''; text('c-error', '');
    const asked = $('c-waiting');
    asked.textContent = '';
    (card.waiting || []).forEach(function (w) {
      const a = document.createElement('a');
      a.setAttribute('href', w.href); a.textContent = 'Waits for your decision: ' + w.text;
      asked.appendChild(a);
    });
    fillNotes(card.notes);
    ['c-title', 'c-done-when', 'c-column', 'c-owner', 'c-size', 'c-note', 'c-save'].forEach(function (id) { $(id).disabled = !writable; });
  }
  function openCard(id) {
    fetch('api/card?id=' + encodeURIComponent(id), { credentials: 'same-origin', cache: 'no-store' })
      .then(function (r) {
        if (!r.ok) {
          throw new Error('no such card');
        }
        return r.json();
      })
      .then(function (card) { fill(card); busy = true; dialog.showModal(); })
      .catch(function (err) { globalThis.alert(err.message); });
  }
  function closeCard() { dialog.close(); }
  dialog.addEventListener('close', function () { busy = false; });
  $('c-close').addEventListener('click', closeCard);
  $('c-cancel').addEventListener('click', closeCard);
  // Only what differs from the card as it was is sent: the note then says what changed.
  function changed(id, was) { const v = $(id).value.trim(); return v !== (was || '').trim() ? v : ''; }
  $('c-save').addEventListener('click', function () {
    const edit = { id: opened.id, title: changed('c-title', opened.title), done_when: changed('c-done-when', opened.done_when),
      owner: changed('c-owner', opened.owner), size: changed('c-size', opened.size), note: $('c-note').value.trim() };
    const column = $('c-column').value;
    let steps = Promise.resolve();
    if (edit.title || edit.done_when || edit.owner || edit.size || edit.note) steps = steps.then(function () { return send('board-edit', edit); });
    if (column !== (opened.column || '')) steps = steps.then(function () { return send('board-move', { id: opened.id, column: column }); });
    steps.then(function () { globalThis.location.reload(); }).catch(function (err) { text('c-error', err.message); });
  });

  // ── a new card ────────────────────────────────────────────────────────
  const adding = $('add');
  if ($('new')) $('new').addEventListener('click', function () { text('a-error', ''); busy = true; adding.showModal(); $('a-title').focus(); });
  adding.addEventListener('close', function () { busy = false; });
  $('a-close').addEventListener('click', function () { adding.close(); });
  $('a-cancel').addEventListener('click', function () { adding.close(); });
  $('a-save').addEventListener('click', function () {
    send('board-add', { parent: $('a-parent').value, title: $('a-title').value, done_when: $('a-done-when').value,
      column: $('a-column').value, owner: $('a-owner').value, size: $('a-size').value })
      .then(function () { globalThis.location.reload(); })
      .catch(function (err) { text('a-error', err.message); });
  });

  // ── the page follows the plan: loaded again when it changes, unless something is open ──
  const version = body.dataset.version;
  globalThis.setInterval(function () {
    if (busy) return;
    fetch('api/version', { credentials: 'same-origin', cache: 'no-store' })
      .then(function (r) { return r.ok ? r.json() : null; })
      .then(function (j) { if (j?.version && j.version !== version && !busy) globalThis.location.reload(); })
      .catch(function () { /* the server is restarting */ });
  }, 10000);
})();
