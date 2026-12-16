// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "umbrellanet/survivor_cards_ui.hpp"

#include <string>
#include <string_view>

namespace umbrellanet {

inline std::string build_admin_dashboard_html() {
    static constexpr std::string_view kAdminPart1 = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>UmbrellaNet — Live Admin &amp; Survivor Telemetry</title>
<style>
:root {
  --bg: #080b10;
  --panel: #10151f;
  --panel-alt: #151c29;
  --border: #232d40;
  --text: #e6edf7;
  --muted: #8b9bb4;
  --crimson: #e11d48;
  --fine: #22c55e;
  --caution: #f59e0b;
  --danger: #ef4444;
  --poison: #a855f7;
  --virus: #38bdf8;
  --cyan: #06b6d4;
}
* { box-sizing: border-box; }
body {
  margin: 0;
  font-family: ui-sans-serif, system-ui, -apple-system, "Segoe UI", Roboto, sans-serif;
  background: radial-gradient(circle at top right, #1a0d16 0%, var(--bg) 42%);
  color: var(--text);
  line-height: 1.45;
}
header {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: space-between;
  gap: 12px;
  padding: 14px 22px;
  background: rgba(16, 21, 31, 0.92);
  border-bottom: 1px solid var(--border);
  position: sticky;
  top: 0;
  z-index: 20;
  backdrop-filter: blur(8px);
}
.brand {
  display: flex;
  align-items: center;
  gap: 12px;
}
.umb-hex {
  width: 28px;
  height: 28px;
  border-radius: 6px;
  background: conic-gradient(#e11d48 0 45deg, #f8fafc 45deg 90deg, #e11d48 90deg 135deg, #f8fafc 135deg 180deg, #e11d48 180deg 225deg, #f8fafc 225deg 270deg, #e11d48 270deg 315deg, #f8fafc 315deg 360deg);
  border: 1px solid #fda4af;
}
.brand h1 {
  margin: 0;
  font-size: 1.08rem;
  letter-spacing: 0.05em;
  text-transform: uppercase;
}
.brand small {
  display: block;
  color: var(--muted);
  font-size: 0.76rem;
}
.toolbar {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 8px;
}
button, input, select, textarea, a.btn-link {
  font: inherit;
  color: var(--text);
  background: var(--panel-alt);
  border: 1px solid var(--border);
  border-radius: 6px;
  padding: 6px 10px;
  text-decoration: none;
}
button, a.btn-link {
  cursor: pointer;
  font-weight: 600;
  font-size: 0.82rem;
  transition: border-color 0.15s, background 0.15s;
}
button:hover, a.btn-link:hover { border-color: #4b5e82; background: #1c2536; }
.btn-danger { background: rgba(225, 29, 72, 0.16); border-color: rgba(225, 29, 72, 0.55); color: #fecdd3; }
.btn-danger:hover { background: rgba(225, 29, 72, 0.3); }
.btn-primary { background: rgba(6, 182, 212, 0.18); border-color: rgba(6, 182, 212, 0.55); color: #cffafe; }
.btn-primary:hover { background: rgba(6, 182, 212, 0.3); }
main {
  max-width: 1480px;
  margin: 0 auto;
  padding: 18px 22px 48px;
  display: flex;
  flex-direction: column;
  gap: 18px;
}
.kpis {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(175px, 1fr));
  gap: 12px;
}
.kpi {
  background: var(--panel);
  border: 1px solid var(--border);
  border-radius: 10px;
  padding: 12px 14px;
}
.kpi .label { color: var(--muted); font-size: 0.76rem; text-transform: uppercase; letter-spacing: 0.04em; }
.kpi .val { font-size: 1.45rem; font-weight: 700; margin-top: 3px; }
.kpi .sub { color: var(--muted); font-size: 0.75rem; margin-top: 2px; }
section.card {
  background: var(--panel);
  border: 1px solid var(--border);
  border-radius: 10px;
  padding: 16px;
}
.sec-hdr {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: space-between;
  gap: 10px;
  margin-bottom: 12px;
}
.sec-hdr h2 {
  margin: 0;
  font-size: 0.96rem;
  letter-spacing: 0.04em;
  text-transform: uppercase;
}
.badge {
  display: inline-flex;
  align-items: center;
  padding: 2px 7px;
  border-radius: 999px;
  font-size: 0.71rem;
  font-weight: 700;
  letter-spacing: 0.03em;
  border: 1px solid transparent;
}
.b-fine { background: rgba(34, 197, 94, 0.16); color: #86efac; border-color: rgba(34, 197, 94, 0.4); }
.b-caution { background: rgba(245, 158, 11, 0.16); color: #fcd34d; border-color: rgba(245, 158, 11, 0.4); }
.b-danger { background: rgba(239, 68, 68, 0.18); color: #fca5a5; border-color: rgba(239, 68, 68, 0.45); }
.b-poison { background: rgba(168, 85, 247, 0.2); color: #e9d5ff; border-color: rgba(168, 85, 247, 0.45); }
.b-bleed { background: rgba(225, 29, 72, 0.22); color: #fecdd3; border-color: rgba(225, 29, 72, 0.5); }
.b-info { background: rgba(56, 189, 248, 0.14); color: #bae6fd; border-color: rgba(56, 189, 248, 0.35); }
.b-muted { background: rgba(139, 155, 180, 0.13); color: #cbd5e1; border-color: rgba(139, 155, 180, 0.3); }
.two-col {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(420px, 1fr));
  gap: 18px;
}
table {
  width: 100%;
  border-collapse: collapse;
  font-size: 0.82rem;
}
th, td {
  text-align: left;
  padding: 7px 9px;
  border-bottom: 1px solid var(--border);
}
th { color: var(--muted); font-weight: 600; font-size: 0.75rem; text-transform: uppercase; }
textarea { width: 100%; min-height: 88px; font-family: ui-monospace, SFMono-Regular, Consolas, monospace; font-size: 0.79rem; }
.form-inline { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; margin-bottom: 10px; }
.empty { color: var(--muted); font-size: 0.84rem; padding: 8px 2px; }
#toast {
  position: fixed;
  right: 18px;
  bottom: 18px;
  padding: 9px 14px;
  border-radius: 8px;
  background: #162032;
  border: 1px solid #38bdf8;
  font-size: 0.82rem;
  display: none;
  z-index: 50;
}
)HTML";

    static constexpr std::string_view kAdminPart2 = R"HTML(
</style>
</head>
<body>
<header>
  <div class="brand">
    <div class="umb-hex"></div>
    <div>
      <h1>UmbrellaNet Command Console</h1>
      <small id="sub-hdr">Connecting to server telemetry...</small>
    </div>
  </div>
  <div class="toolbar">
    <span id="auth-pill" class="badge b-muted">Open Local Mode</span>
    <a class="btn-link" href="/players" target="_blank" rel="noopener">Public /players</a>
    <button id="btn-pause" onclick="togglePause()">Pause Auto-Refresh</button>
    <button class="btn-primary" onclick="fetchOverview(true)">Refresh Now</button>
    <button onclick="promptToken()">Set Admin Token</button>
  </div>
</header>

<main>
  <div class="kpis" id="kpi-strip"></div>

  <section class="card">
    <div class="sec-hdr">
      <h2>Live Rooms &amp; In-Game NETAQ Survivor Telemetry</h2>
      <span class="badge b-info" id="rooms-badge">0 Active</span>
    </div>
    <div id="rooms-container" class="rooms-grid"></div>
  </section>

  <section class="card">
    <div class="sec-hdr">
      <h2>Connected Sessions (US / PAL SNAP &amp; JP cnLBS / GSLOGIN)</h2>
      <span class="badge b-muted" id="sessions-badge">0 Online</span>
    </div>
    <div style="overflow-x:auto">
      <table>
        <thead>
          <tr>
            <th>Game</th><th>User / Handle</th><th>Region &amp; Transport</th><th>Location</th>
            <th>Character &amp; Condition</th><th>Weapon / Virus</th><th>Peer IP</th><th>Uptime</th><th>Action</th>
          </tr>
        </thead>
        <tbody id="sessions-tbody"></tbody>
      </table>
    </div>
  </section>

  <div class="two-col">
    <section class="card">
      <div class="sec-hdr">
        <h2>Survivor Account Management</h2>
        <span class="badge b-muted" id="acc-badge">0 Accounts</span>
      </div>
      <form class="form-inline" onsubmit="saveAccount(event)">
        <input id="acc-user" placeholder="Username (1-14 ASCII)" maxlength="14" required>
        <input id="acc-pass" placeholder="Password (1-14 ASCII)" maxlength="14" required>
        <button type="submit" class="btn-primary">Create / Reset Password</button>
      </form>
      <div style="max-height:290px;overflow-y:auto">
        <table>
          <thead><tr><th>ID</th><th>Username</th><th>JP Handles</th><th>Status</th><th>Actions</th></tr></thead>
          <tbody id="acc-tbody"></tbody>
        </table>
      </div>
    </section>

    <section class="card">
      <div class="sec-hdr">
        <h2>Live TOP_INFOR.HTM Announcements (MOTD)</h2>
        <button class="btn-primary" onclick="saveMotd()">Publish MOTD Live</button>
      </div>
      <div style="display:flex;flex-direction:column;gap:10px">
        <div>
          <div style="font-size:0.76rem;color:var(--muted);margin-bottom:4px">Outbreak File 1 (01/TOP_INFOR.HTM)</div>
          <textarea id="motd-f1"></textarea>
        </div>
        <div>
          <div style="font-size:0.76rem;color:var(--muted);margin-bottom:4px">Outbreak File #2 (04/TOP_INFOR.HTM)</div>
          <textarea id="motd-f2"></textarea>
        </div>
      </div>
    </section>
  </div>

  <section class="card">
    <div class="sec-hdr">
      <h2>DATABASE.HTM Scenario Clear Rankings</h2>
      <div style="display:flex;gap:8px">
        <button class="btn-danger" onclick="clearRankings('reobf1')">Clear File 1</button>
        <button class="btn-danger" onclick="clearRankings('reobf2')">Clear File #2</button>
        <button class="btn-danger" onclick="clearRankings('all')">Clear All</button>
      </div>
    </div>
    <div style="overflow-x:auto">
      <table>
        <thead><tr><th>Game</th><th>Scenario</th><th>Difficulty</th><th>Clear Time</th><th>Result Points</th><th>Session</th></tr></thead>
        <tbody id="rank-tbody"></tbody>
      </table>
    </div>
  </section>
</main>

<div id="toast"></div>
<script>
let paused = false;
let motdLoaded = false;
let adminToken = sessionStorage.getItem('umbrellanet_admin_token') || new URLSearchParams(location.search).get('token') || '';
if (adminToken) sessionStorage.setItem('umbrellanet_admin_token', adminToken);
)HTML";

    static constexpr std::string_view kAdminPart3 = R"HTML(
function toast(msg, isErr) {
  const el = document.getElementById('toast');
  el.textContent = msg;
  el.style.borderColor = isErr ? '#ef4444' : '#38bdf8';
  el.style.display = 'block';
  clearTimeout(el._t);
  el._t = setTimeout(() => { el.style.display = 'none'; }, 2600);
}
function promptToken() {
  const v = prompt('Enter UmbrellaNet Admin Token (leave blank for none):', adminToken);
  if (v === null) return;
  adminToken = v.trim();
  sessionStorage.setItem('umbrellanet_admin_token', adminToken);
  motdLoaded = false;
  fetchOverview(true);
}
function togglePause() {
  paused = !paused;
  document.getElementById('btn-pause').textContent = paused ? 'Resume Auto-Refresh' : 'Pause Auto-Refresh';
}
async function apiCall(path, method = 'GET', payload = null) {
  const headers = {};
  if (adminToken) headers['Authorization'] = 'Bearer ' + adminToken;
  if (payload !== null) headers['Content-Type'] = 'application/json';
  const res = await fetch(path, { method, headers, body: payload !== null ? JSON.stringify(payload) : undefined });
  if (res.status === 401) {
    document.getElementById('auth-pill').className = 'badge b-danger';
    document.getElementById('auth-pill').textContent = 'Auth Required (401)';
    throw new Error('Unauthorized — click "Set Admin Token"');
  }
  document.getElementById('auth-pill').className = adminToken ? 'badge b-fine' : 'badge b-muted';
  document.getElementById('auth-pill').textContent = adminToken ? 'Token Authenticated' : 'Local / LAN';
  return await res.json();
}
function condBadge(cond) {
  const c = String(cond || 'Standby');
  if (c === 'Fine') return '<span class="badge b-fine">FINE</span>';
  if (c === 'Caution') return '<span class="badge b-caution">CAUTION</span>';
  if (c === 'Danger' || c === 'Down' || c === 'Dead') return `<span class="badge b-danger">${esc(c.toUpperCase())}</span>`;
  if (c === 'Zombie') return '<span class="badge b-poison">ZOMBIE</span>';
  return `<span class="badge b-muted">${esc(c.toUpperCase())}</span>`;
}

async function fetchOverview(forceMotd) {
  try {
    const d = await apiCall('/api/admin/overview');
    const st = d.status || {};
    const m1 = (st.modules && st.modules.reobf1) || {};
    const m2 = (st.modules && st.modules.reobf2) || {};
    const p = st.ports || {};

    document.getElementById('sub-hdr').textContent =
      `Public IP ${st.public_ip || '-'} · HTTP :${p.http || 0} · app01 :${p.app01_tcp || 0} · SNAP UDP :${p.snap_udp || 0} · JP F1 :${p.f1_lbs_tcp || 0}/${p.f1_gs_tcp || 0} · JP F2 :${p.f2_lbs_tcp || 0}/${p.f2_gs_tcp || 0}`;

    const totPlayers = (m1.online_players || 0) + (m2.online_players || 0);
    const totRooms = (m1.open_rooms || 0) + (m2.open_rooms || 0);
    const totMatches = (m1.active_matches || 0) + (m2.active_matches || 0);
    document.getElementById('kpi-strip').innerHTML = `
      <div class="kpi"><div class="label">Online Survivors</div><div class="val">${totPlayers}</div><div class="sub">F1: ${m1.online_players || 0} · F2: ${m2.online_players || 0}</div></div>
      <div class="kpi"><div class="label">Active Matches</div><div class="val">${totMatches}</div><div class="sub">F1: ${m1.active_matches || 0} · F2: ${m2.active_matches || 0}</div></div>
      <div class="kpi"><div class="label">Waiting Rooms</div><div class="val">${totRooms}</div><div class="sub">F1: ${m1.open_rooms || 0} · F2: ${m2.open_rooms || 0}</div></div>
      <div class="kpi"><div class="label">Registered Accounts</div><div class="val">${st.registered_accounts || 0}</div><div class="sub">Shared SNAP &amp; KDDI DB</div></div>
    `;

    const allRooms = [
      ...(m1.rooms || []).map(r => ({...r, _gameLabel: 'Outbreak File 1'})),
      ...(m2.rooms || []).map(r => ({...r, _gameLabel: 'Outbreak File #2'}))
    ];
    document.getElementById('rooms-badge').textContent = `${allRooms.length} Room(s)`;
    const rc = document.getElementById('rooms-container');
    rc.innerHTML = allRooms.length === 0
      ? '<div class="empty">No active rooms or matches right now. Launch a room from PCSX2 or PS2 to watch live NETAQ telemetry.</div>'
      : allRooms.map(r => renderRoomCard(r, { isAdmin: true })).join('');

    const allPlayers = [
      ...(m1.players || []).map(x => ({...x, _g: 'File 1'})),
      ...(m2.players || []).map(x => ({...x, _g: 'File #2'}))
    ];
    document.getElementById('sessions-badge').textContent = `${allPlayers.length} Online`;
    const stb = document.getElementById('sessions-tbody');
    stb.innerHTML = allPlayers.length === 0
      ? '<tr><td colspan="9" class="empty">No active client sessions.</td></tr>'
      : allPlayers.map(pl => {
          const t = pl.telemetry || {};
          const locLabel = t.active && t.room_name ? `${pl.room_name} (${t.room_name})` : (pl.room_name ? `${pl.channel_name} / ${pl.room_name}` : pl.channel_name);
          return `<tr>
            <td>${esc(pl._g)}</td>
            <td><strong>${esc(pl.nickname || pl.username)}</strong> <span style="color:var(--muted)">(${esc(pl.username)})</span></td>
            <td>${esc(pl.region)} · ${esc(pl.transport)}</td>
            <td>${esc(locLabel)}</td>
            <td>${esc(t.character_name || '-')} ${t.active ? condBadge(t.condition) : ''}</td>
            <td>${t.active ? `${esc(t.equipped_weapon)} (${t.virus_min_pct}–${t.virus_max_pct}% V)` : '-'}</td>
            <td>${esc(pl.peer_ip || '-')}</td>
            <td>${pl.connected_s || 0}s</td>
            <td><button class="btn-danger" style="padding:3px 8px" onclick="kickPlayer(${pl.user_id})">Kick</button></td>
          </tr>`;
        }).join('');

    const accs = d.accounts || [];
    document.getElementById('acc-badge').textContent = `${accs.length} Accounts`;
    document.getElementById('acc-tbody').innerHTML = accs.length === 0
      ? '<tr><td colspan="5" class="empty">No registered accounts yet.</td></tr>'
      : accs.map(a => `<tr>
          <td>${a.user_id}</td>
          <td><strong>${esc(a.username)}</strong></td>
          <td style="color:var(--muted)">F1:${a.jp_f1_slots || 0} / F2:${a.jp_f2_slots || 0}</td>
          <td>${a.banned ? '<span class="badge b-danger">BANNED</span>' : '<span class="badge b-fine">ACTIVE</span>'}</td>
          <td style="display:flex;gap:5px">
            <button onclick="toggleBan(${a.user_id}, ${!a.banned})">${a.banned ? 'Unban' : 'Ban'}</button>
            <button class="btn-danger" onclick="deleteAccount(${a.user_id})">Delete</button>
          </td>
        </tr>`).join('');

    if ((!motdLoaded || forceMotd) && d.motd) {
      document.getElementById('motd-f1').value = d.motd.f1_top_infor || '';
      document.getElementById('motd-f2').value = d.motd.f2_top_infor || '';
      motdLoaded = true;
    }

    const r1 = ((d.rankings && d.rankings.reobf1) || []).map(x => ({...x, _g: 'File 1'}));
    const r2 = ((d.rankings && d.rankings.reobf2) || []).map(x => ({...x, _g: 'File #2'}));
    const ranks = [...r1, ...r2];
    document.getElementById('rank-tbody').innerHTML = ranks.length === 0
      ? '<tr><td colspan="6" class="empty">No scenario clears recorded yet.</td></tr>'
      : ranks.map(r => {
          const sec = Math.floor((r.clear_time_frames || 0) / 60);
          return `<tr>
            <td>${esc(r._g)}</td>
            <td>Scenario #${r.scenario_id}</td>
            <td>${diffName(r.difficulty)}</td>
            <td>${Math.floor(sec / 60)}m ${sec % 60}s (${r.clear_time_frames}f)</td>
            <td><strong>${r.result_points} P</strong></td>
            <td style="color:var(--muted)">${esc(r.gamesess || '-')}</td>
          </tr>`;
        }).join('');
  } catch (e) {
    toast(e.message || 'Failed to load admin overview', true);
  }
}

async function kickPlayer(uid) {
  try {
    await apiCall('/api/admin/kick', 'POST', { user_id: uid });
    toast('Kicked user #' + uid);
    fetchOverview(false);
  } catch (e) { toast(e.message, true); }
}
async function closeRoom(roid) {
  try {
    await apiCall('/api/admin/rooms/close', 'POST', { room_oid: roid });
    toast('Closed room #' + roid);
    fetchOverview(false);
  } catch (e) { toast(e.message, true); }
}
async function saveAccount(ev) {
  ev.preventDefault();
  const u = document.getElementById('acc-user').value.trim();
  const p = document.getElementById('acc-pass').value;
  try {
    const r = await apiCall('/api/admin/accounts', 'POST', { action: 'create', username: u, password: p });
    if (!r.ok) throw new Error(r.error || 'Account update failed');
    document.getElementById('acc-user').value = '';
    document.getElementById('acc-pass').value = '';
    toast('Saved account ' + u);
    fetchOverview(false);
  } catch (e) { toast(e.message, true); }
}
async function toggleBan(uid, ban) {
  try {
    await apiCall('/api/admin/accounts', 'POST', { action: ban ? 'ban' : 'unban', user_id: uid });
    toast((ban ? 'Banned' : 'Unbanned') + ' user #' + uid);
    fetchOverview(false);
  } catch (e) { toast(e.message, true); }
}
async function deleteAccount(uid) {
  try {
    await apiCall('/api/admin/accounts', 'POST', { action: 'delete', user_id: uid });
    toast('Deleted user #' + uid);
    fetchOverview(false);
  } catch (e) { toast(e.message, true); }
}
async function saveMotd() {
  try {
    const f1 = document.getElementById('motd-f1').value;
    const f2 = document.getElementById('motd-f2').value;
    await apiCall('/api/admin/motd', 'POST', { f1_top_infor: f1, f2_top_infor: f2 });
    toast('Updated live TOP_INFOR.HTM announcements');
    fetchOverview(true);
  } catch (e) { toast(e.message, true); }
}
async function clearRankings(game) {
  try {
    await apiCall('/api/admin/rankings/clear', 'POST', { game });
    toast('Cleared rankings (' + game + ')');
    fetchOverview(false);
  } catch (e) { toast(e.message, true); }
}

fetchOverview(true);
setInterval(() => { if (!paused) fetchOverview(false); }, 1500);
</script>
</body>
</html>
)HTML";

    std::string out;
    out.reserve(kAdminPart1.size() + kSurvivorCardCss.size() + kAdminPart2.size() + kSurvivorCardJsPart1.size() +
                kSurvivorCardJsPart2.size() + kSurvivorCardJsPart3.size() + kAdminPart3.size());
    out.append(kAdminPart1);
    out.append(kSurvivorCardCss);
    out.append(kAdminPart2);
    out.append(kSurvivorCardJsPart1);
    out.append(kSurvivorCardJsPart2);
    out.append(kSurvivorCardJsPart3);
    out.append(kAdminPart3);
    return out;
}

}  // namespace umbrellanet
