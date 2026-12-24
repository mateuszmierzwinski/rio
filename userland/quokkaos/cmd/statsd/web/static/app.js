// statsd's page: polls /api/stats and redraws. Text is set with
// textContent only, so nothing the board reports is ever parsed as HTML.
"use strict";

const $ = (id) => document.getElementById(id);

function duration(sec) {
  const s = Math.floor(sec);
  const d = Math.floor(s / 86400), h = Math.floor((s % 86400) / 3600);
  const m = Math.floor((s % 3600) / 60), r = s % 60;
  return (d ? d + "d " : "") + (h ? h + "h " : "") + m + "m " + r + "s";
}

function bytes(n) {
  const v = Number(n);
  if (!isFinite(v)) return "—";
  const units = ["B", "KiB", "MiB", "GiB"];
  let i = 0, x = v;
  while (x >= 1024 && i < units.length - 1) { x /= 1024; i++; }
  return x.toFixed(i ? 1 : 0) + " " + units[i];
}

// celsius is the die temperature as shown: one decimal and the unit, or a
// dash when the board sent no number (absent or unreadable sensor).
function celsius(t) {
  return typeof t === "number" && isFinite(t) ? t.toFixed(1) + " °C" : "—";
}

function row(cells) {
  const tr = document.createElement("tr");
  for (const c of cells) {
    const td = document.createElement("td");
    td.textContent = c === undefined || c === "" ? "—" : c;
    tr.appendChild(td);
  }
  return tr;
}

function fill(tbody, rows) {
  tbody.replaceChildren(...rows.map(row));
}

function cpus(list) {
  $("cpus").replaceChildren(...list.map((c) => {
    const box = document.createElement("div");
    box.className = "cpu";
    const label = document.createElement("b");
    label.textContent = c.name + " · " + c.busy_pct.toFixed(0) + "%";
    const bar = document.createElement("div");
    bar.className = "bar";
    const span = document.createElement("span");
    span.style.width = Math.min(100, c.busy_pct) + "%";
    bar.appendChild(span);
    box.append(label, bar);
    return box;
  }));
}

function draw(s) {
  $("host").textContent = s.host || "board";
  $("uptime").textContent = duration(s.uptime_sec);
  $("kernel").textContent = s.kernel || "";
  $("load").textContent = (s.load || "").split(" ").slice(0, 3).join(" ") || "—";
  $("switches").textContent = s.switches + " context switches";
  const cached = s.memory.cached_kb || 0;
  const used = Math.max(0, s.memory.total_kb - s.memory.free_kb - cached);
  $("mem").textContent = bytes(used * 1024) + " / " + bytes(s.memory.total_kb * 1024) +
    " (cache " + bytes(cached * 1024) + ", dirty " + bytes((s.memory.dirty_kb || 0) * 1024) + ")";
  $("membar").style.width = (s.memory.total_kb ? (100 * used) / s.memory.total_kb : 0) + "%";
  $("temp").textContent = celsius(s.temp_c);
  cpus(s.cpus || []);
  fill($("procs"), (s.processes || []).map((p) => [p.pid, p.name, p.ppid, p.uid, p.state,
    bytes(p.memory_bytes), duration(Number(p.alive_sec) || 0), p.niceness, p.fds]));
  fill($("mounts"), (s.mounts || []).map((m) => [m.source, m.at, m.type]));
}

async function tick() {
  try {
    const r = await fetch("/api/stats", { cache: "no-store" });
    if (!r.ok) throw new Error(r.status);
    draw(await r.json());
    $("live").textContent = "live";
    $("live").className = "pill";
  } catch (e) {
    $("live").textContent = "unreachable";
    $("live").className = "pill stale";
  }
}

tick();
setInterval(tick, 2000);
