// SPDX-License-Identifier: MIT
// planview client: tree filtering, expand/collapse with remembered state, anchor reveal, auto-reload.
// No charting here: progress bars are server-side SVG.
(function () {
  'use strict';
  var KEY = 'planview.state.v2';
  var $ = function (id) { return document.getElementById(id); };
  var all = function (sel, root) { return Array.prototype.slice.call((root || document).querySelectorAll(sel)); };

  var q = $('q'), owner = $('owner'), readyOnly = $('readyonly'), count = $('count');
  var toggles = all('[data-status-toggle]');
  var leaves = all('#tree li[data-row]');
  var taskNodes = all('#tree li.node.task');
  var trackNodes = all('#tree > li.node.track');
  var details = all('#tree details[data-key]');
  var branches = all('#tree ul');

  function load() {
    try { return JSON.parse(window.localStorage.getItem(KEY) || '{}') || {}; } catch (e) { return {}; }
  }
  var state = load();
  state.open = state.open || {};
  function save() {
    try { window.localStorage.setItem(KEY, JSON.stringify(state)); } catch (e) { /* storage unavailable */ }
  }

  // Restore filters.
  if (typeof state.q === 'string') q.value = state.q;
  if (typeof state.owner === 'string') owner.value = state.owner;
  readyOnly.checked = !!state.readyOnly;
  if (state.hidden) toggles.forEach(function (t) { t.checked = !state.hidden[t.value]; });

  // Remember the server's default open state, then let user choices override it.
  details.forEach(function (d) {
    d.setAttribute('data-def', d.open ? '1' : '0');
    d.querySelector('summary').addEventListener('click', function () {
      // Runs before the browser toggles the element, so the new state is the inverse.
      state.open[d.getAttribute('data-key')] = !d.open;
      save();
      window.setTimeout(markLast, 0);
    });
  });
  function baseOpen(d) {
    var k = d.getAttribute('data-key');
    return Object.prototype.hasOwnProperty.call(state.open, k) ? state.open[k] : d.getAttribute('data-def') === '1';
  }
  function visible(el) { return el.style.display !== 'none'; }

  function markLast() {
    branches.forEach(function (ul) {
      var kids = Array.prototype.filter.call(ul.children, function (c) { return c.tagName === 'LI'; });
      var last = null;
      kids.forEach(function (li) { li.classList.remove('lastvis'); if (visible(li)) last = li; });
      if (last) last.classList.add('lastvis');
    });
  }

  function apply() {
    var text = (q.value || '').trim().toLowerCase();
    var hidden = {};
    toggles.forEach(function (t) { if (!t.checked) hidden[t.value] = true; });
    var who = owner.value, onlyReady = readyOnly.checked;
    var narrowing = text !== '' || onlyReady || who !== '';
    var shown = 0;

    leaves.forEach(function (li) {
      var ok = !hidden[li.getAttribute('data-status')] &&
        (who === '' || li.getAttribute('data-owner') === who) &&
        (!onlyReady || li.getAttribute('data-ready') === '1') &&
        (text === '' || (li.getAttribute('data-search') || '').indexOf(text) !== -1);
      li.style.display = ok ? '' : 'none';
      if (ok) shown++;
    });
    taskNodes.forEach(function (n) {
      var any = all('li[data-row]', n).some(visible);
      n.style.display = any ? '' : 'none';
    });
    trackNodes.forEach(function (n) {
      var any = all('li.node.task', n).some(visible);
      n.style.display = any ? '' : 'none';
    });
    details.forEach(function (d) {
      d.open = narrowing ? visible(d.parentElement) : baseOpen(d);
    });
    markLast();
    count.textContent = shown + ' of ' + leaves.length + ' shown';
    state.q = q.value; state.owner = who; state.readyOnly = onlyReady; state.hidden = hidden;
    save();
  }

  function setAll(open) {
    details.forEach(function (d) { state.open[d.getAttribute('data-key')] = open; d.open = open; });
    save();
    markLast();
  }
  $('expand').addEventListener('click', function () { setAll(true); });
  $('collapse').addEventListener('click', function () { setAll(false); });

  function clearFilters() {
    q.value = ''; owner.value = ''; readyOnly.checked = false;
    toggles.forEach(function (t) { t.checked = true; });
    apply();
  }

  // Open every collapsed ancestor of an anchored item, then scroll to it.
  function reveal(id) {
    var el = id && $(id);
    if (!el || !$('tree').contains(el)) return;
    if (!visible(el) || (el.closest && el.closest('li[style*="none"]'))) clearFilters();
    for (var p = el; p; p = p.parentElement) {
      if (p.tagName === 'DETAILS') p.open = true;
    }
    var own = el.querySelector(':scope > details');
    if (own) own.open = true;
    markLast();
    el.scrollIntoView({ block: 'start' });
    el.classList.add('flash');
    window.setTimeout(function () { el.classList.remove('flash'); }, 1600);
  }
  document.addEventListener('click', function (e) {
    var a = e.target.closest ? e.target.closest('a[href^="#"]') : null;
    if (!a) return;
    var id = a.getAttribute('href').slice(1);
    if (!$(id) || !$('tree').contains($(id))) return;
    e.preventDefault();
    if (window.history && window.history.replaceState) window.history.replaceState(null, '', '#' + id);
    reveal(id);
  });

  q.addEventListener('input', apply);
  owner.addEventListener('change', apply);
  readyOnly.addEventListener('change', apply);
  toggles.forEach(function (t) { t.addEventListener('change', apply); });
  apply();
  if (window.location.hash) reveal(window.location.hash.slice(1));

  // Reload when the CSV changes (checked every 15 s); filters and open nodes survive via localStorage.
  var version = document.body.getAttribute('data-version');
  window.setInterval(function () {
    if (!window.fetch) return;
    fetch('api/version', { credentials: 'same-origin', cache: 'no-store' })
      .then(function (r) { return r.ok ? r.json() : null; })
      .then(function (j) { if (j && j.version && j.version !== version) window.location.reload(); })
      .catch(function () { /* server restarting or offline */ });
  }, 15000);
})();
