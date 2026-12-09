'use strict';

/* Campus Football frontend.
   - Inside Telegram: logs in with the signed Mini App data (Authorization: tma <initData>),
     which the server verifies with the bot token.
   - In a normal browser against a server without a bot token: development identity header
     (X-Dev-Telegram-Id). That mode is NOT real authentication. */

const tg = window.Telegram?.WebApp;
const initData = (tg && typeof tg.initData === 'string') ? tg.initData : '';
const tgUser = initData ? (tg.initDataUnsafe?.user || null) : null;
const startParam = initData ? String(tg.initDataUnsafe?.start_param || '') : '';

if (tg) {
  try { tg.ready(); tg.expand(); } catch (_) { /* ignore */ }
  try { tg.setHeaderColor('#07110c'); tg.setBackgroundColor('#07110c'); } catch (_) { /* older clients */ }
  try { tg.setBottomBarColor('#07110c'); } catch (_) { /* older clients */ }
  try { tg.disableVerticalSwipes(); } catch (_) { /* older clients */ }
}

const POSITIONS = ['GK', 'CB', 'LB', 'RB', 'CDM', 'CM', 'AM', 'LW', 'RW', 'CF'];
const API_BASE = location.protocol.startsWith('http') ? '' : 'http://127.0.0.1:8080';
const POLL_MS = 30000;

const $ = (id) => document.getElementById(id);
const esc = (value) => String(value ?? '').replace(/[&<>"']/g,
  (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

/* ---------- identity ---------- */
function storageGet(key) { try { return localStorage.getItem(key); } catch (_) { return null; } }
function storageSet(key, value) { try { localStorage.setItem(key, value); } catch (_) { /* ignore */ } }

const identity = tgUser?.id
  ? { id: String(tgUser.id), source: 'telegram' }
  : { id: storageGet('cf_dev_id') || '10001', source: 'dev' };

/* ---------- state ---------- */
const state = {
  config: null,           // from GET /api/config
  matches: [],
  matchesLoaded: false,
  matchesError: null,
  filter: 'all',
  myTab: 'joined',
  profile: null,          // saved profile from the server, or null
  pos: { main: null, playable: new Set() },
  currentMatch: null,
  join: { team: null, position: null },
  detailToken: 0,
  activeScreen: 'matchesScreen',
  returnScreen: 'matchesScreen',
  gated: false,
};

const verifiedLogin = () => identity.source === 'telegram' && state.config?.authMode === 'telegram';

/* ---------- API ---------- */
class ApiError extends Error {
  constructor(status, message) { super(message); this.status = status; }
}

async function api(method, path, body, { asUser } = {}) {
  const headers = {};
  if (asUser) headers['X-Dev-Telegram-Id'] = asUser;                       // demo-data helper only
  else if (verifiedLogin()) headers.Authorization = 'tma ' + initData;     // real Telegram login
  else if (state.config?.devIdentityAllowed !== false) headers['X-Dev-Telegram-Id'] = identity.id;
  const options = { method, headers };
  if (body !== undefined) { headers['Content-Type'] = 'application/json'; options.body = JSON.stringify(body); }
  let response;
  try { response = await fetch(API_BASE + path, options); }
  catch (_) { throw new ApiError(0, 'Cannot reach the server. Make sure campus_football_api is running.'); }
  let data = null;
  try { data = await response.json(); } catch (_) { /* non-JSON body */ }
  if (!response.ok || (data && data.ok === false)) {
    if (response.status === 401 && !asUser && state.config?.authMode === 'telegram') {
      showGate(identity.source === 'telegram' ? 'expired' : 'open-in-telegram');
    }
    throw new ApiError(response.status, data?.message || `Request failed (HTTP ${response.status})`);
  }
  return data || {};
}

/* ---------- small UI helpers ---------- */
function toast(message, isError = false) {
  const node = $('toast');
  node.textContent = message;
  node.classList.toggle('error', isError);
  node.classList.add('show');
  haptic(isError ? 'error' : 'success');
  clearTimeout(toast.timer);
  toast.timer = setTimeout(() => node.classList.remove('show'), isError ? 4500 : 2600);
}
function setFormError(id, message) {
  const node = $(id);
  node.textContent = message || '';
  node.classList.toggle('visible', Boolean(message));
}
function haptic(kind) {
  if (!tg?.HapticFeedback) return;
  try { tg.HapticFeedback.notificationOccurred(kind); } catch (_) { /* ignore */ }
}
function hapticTick() {
  if (tg?.HapticFeedback) { try { tg.HapticFeedback.selectionChanged(); } catch (_) { /* ignore */ } }
}
function showScreen(id) {
  state.activeScreen = id;
  document.querySelectorAll('.screen').forEach((s) => s.classList.toggle('active', s.id === id));
  // The detail screen belongs to the tab it was opened from.
  const navTarget = id === 'matchDetailScreen' ? state.returnScreen : id;
  document.querySelectorAll('.nav-item').forEach((b) => b.classList.toggle('active', b.dataset.screen === navTarget));
  if (tg?.BackButton) {
    try { if (id === 'matchDetailScreen') tg.BackButton.show(); else tg.BackButton.hide(); } catch (_) { /* ignore */ }
  }
  hapticTick();
  window.scrollTo(0, 0);
}
async function withBusy(button, task) {
  if (button?.dataset.busy) return;
  const label = button ? button.textContent : '';
  if (button) { button.dataset.busy = '1'; button.disabled = true; button.textContent = 'Please wait…'; }
  try { return await task(); }
  catch (error) { toast(error.message || 'Something went wrong.', true); }
  finally {
    if (button && button.isConnected) {
      delete button.dataset.busy; button.disabled = false; button.textContent = label;
    }
  }
}
// Two-step confirmation for destructive buttons (window.confirm is unreliable in Telegram).
function confirmThen(button, armedLabel, task) {
  if (button.dataset.armed) {
    clearTimeout(Number(button.dataset.armed));
    delete button.dataset.armed;
    return task();
  }
  const original = button.textContent;
  button.textContent = armedLabel;
  button.classList.add('armed');
  button.dataset.armed = String(setTimeout(() => {
    delete button.dataset.armed;
    if (button.isConnected) { button.textContent = original; button.classList.remove('armed'); }
  }, 4000));
}
function safeImageUrl(url) { return typeof url === 'string' && /^https:\/\//i.test(url) ? url : 'assets/avatar-placeholder.svg'; }

/* ---------- gate: shown instead of the app when login is impossible ---------- */
function showGate(kind, detail) {
  state.gated = true;
  document.body.classList.add('gated');
  $('gate').hidden = false;
  const link = $('gateLink'), retry = $('gateRetry');
  link.hidden = true; retry.hidden = true;
  if (kind === 'open-in-telegram') {
    $('gateIcon').textContent = '⚽';
    $('gateTitle').textContent = 'Open Campus Football in Telegram';
    $('gateText').textContent = 'This app signs you in with your Telegram account, so it only works inside Telegram.';
    const bot = state.config?.botUsername;
    if (bot) {
      const base = state.config.miniAppShortName ? `https://t.me/${bot}/${state.config.miniAppShortName}` : `https://t.me/${bot}`;
      link.href = base; link.hidden = false;
    }
  } else if (kind === 'expired') {
    $('gateIcon').textContent = '⏱';
    $('gateTitle').textContent = 'Session expired';
    $('gateText').textContent = 'Please close this window and open the app again from Telegram.';
    retry.textContent = 'Reload'; retry.hidden = false;
  } else {
    $('gateIcon').textContent = '⚠';
    $('gateTitle').textContent = 'Cannot reach the server';
    $('gateText').textContent = detail || 'Make sure campus_football_api is running, then try again.';
    retry.textContent = 'Try again'; retry.hidden = false;
  }
}
function hideGate() {
  state.gated = false;
  document.body.classList.remove('gated');
  $('gate').hidden = true;
}

/* ---------- date helpers (API uses DD/MM/YYYY and HH:MM, server local time) ---------- */
function parseMatchTime(dateText, timeText) {
  const [d, mo, y] = String(dateText).split('/').map(Number);
  const [h, mi] = String(timeText).split(':').map(Number);
  return new Date(y, mo - 1, d, h, mi);
}
const startOf = (m) => parseMatchTime(m.date, m.startTime);
const endOf = (m) => parseMatchTime(m.date, m.endTime);
function toApiDate(inputValue) { const [y, m, d] = inputValue.split('-'); return `${d}/${m}/${y}`; }
function toInputDate(apiDate) { const [d, m, y] = apiDate.split('/'); return `${y}-${m}-${d}`; }
function dateInputValue(offsetDays = 0) {
  const t = new Date(); t.setDate(t.getDate() + offsetDays);
  return `${t.getFullYear()}-${String(t.getMonth() + 1).padStart(2, '0')}-${String(t.getDate()).padStart(2, '0')}`;
}
const todayInputValue = dateInputValue;
function prettyDate(m) {
  const start = startOf(m);
  const sameYear = start.getFullYear() === new Date().getFullYear();
  return start.toLocaleDateString('en-GB', {
    weekday: 'short', day: '2-digit', month: 'short', ...(sameYear ? {} : { year: 'numeric' }),
  });
}
function minutesBetween(start, end) {
  const [sh, sm] = start.split(':').map(Number), [eh, em] = end.split(':').map(Number);
  return eh * 60 + em - (sh * 60 + sm);
}

/* ---------- match helpers ---------- */
function matchStatus(m) {
  if (m.cancelled) return { key: 'cancelled', label: 'CANCELLED' };
  const now = new Date();
  if (endOf(m) <= now) return { key: 'finished', label: 'FINISHED' };
  if (startOf(m) <= now) return { key: 'live', label: 'IN PROGRESS' };
  const full = m.teamAPlayers.length >= m.playersPerTeam && m.teamBPlayers.length >= m.playersPerTeam;
  return full ? { key: 'full', label: 'FULL' } : { key: 'open', label: 'OPEN' };
}
const isEditable = (m) => !m.cancelled && startOf(m) > new Date();
function myEntry(m) {
  const a = m.teamAPlayers.find((p) => p.telegramId === identity.id);
  if (a) return { team: 'A', player: a };
  const b = m.teamBPlayers.find((p) => p.telegramId === identity.id);
  return b ? { team: 'B', player: b } : null;
}
function organizerName(m) {
  if (m.organizerTelegramId === identity.id) return 'You';
  return m.organizer?.displayName || 'Organizer';
}
function visibleMatches() {
  return state.matches
    .filter((m) => endOf(m) > new Date())
    .filter((m) => state.filter === 'all' || m.playersPerTeam === Number(state.filter))
    .sort((a, b) => startOf(a) - startOf(b));
}

/* ---------- match cards ---------- */
const FORMAT_ICON = { 7: 'assets/i-7.png', 11: 'assets/i-11.png' };
function meterHtml(count, total) {
  const pct = total ? Math.min(100, Math.round(100 * count / total)) : 0;
  return `<div class="meter"><i style="width:${pct}%"></i></div>`;
}
function facesHtml(m) {
  const players = [...m.teamAPlayers, ...m.teamBPlayers];
  if (!players.length) return '';
  const shown = players.slice(0, 6).map((p) =>
    `<img src="${esc(safeImageUrl(p.profile?.photoUrl))}" alt="" loading="lazy" referrerpolicy="no-referrer" onerror="this.onerror=null;this.src='assets/avatar-placeholder.svg'">`).join('');
  return `<div class="faces">${shown}<span>${players.length} ${players.length === 1 ? 'player' : 'players'} joined</span></div>`;
}
function matchCardHtml(m, roleLine = '') {
  const status = matchStatus(m);
  const mine = myEntry(m);
  const n = m.playersPerTeam;
  const start = startOf(m);
  const month = start.toLocaleDateString('en-GB', { month: 'short' }).toUpperCase();
  const a = m.teamAPlayers.length, b = m.teamBPlayers.length;
  return `
    <article class="match-card fmt-${n}${m.cancelled ? ' is-cancelled' : ''}${mine ? ' is-mine' : ''}">
      <div class="mc-head">
        <div class="date-tile"><b>${start.getDate()}</b><span>${month}</span></div>
        <div class="mc-when"><div class="match-id">MATCH #${m.matchId}</div><h3>${esc(prettyDate(m))}</h3><div class="match-meta">🕔 ${esc(m.startTime)}–${esc(m.endTime)} · Organizer ${esc(organizerName(m))}</div></div>
        <span class="format-pill"><img src="${FORMAT_ICON[n] || FORMAT_ICON[7]}" alt="">${n} vs ${n}</span>
      </div>
      <div class="team-row">
        <div class="team-box a"><strong><i class="team-dot a"></i>${esc(m.teamA)}</strong><span>${a}/${n} players</span>${meterHtml(a, n)}</div>
        <div class="vs">VS</div>
        <div class="team-box b"><strong><i class="team-dot b"></i>${esc(m.teamB)}</strong><span>${b}/${n} players</span>${meterHtml(b, n)}</div>
      </div>
      ${facesHtml(m)}
      ${roleLine ? `<div class="card-role">${roleLine}</div>` : ''}
      <div class="card-footer"><span class="status status-${status.key}">${status.label}${mine && !roleLine ? ` · YOU’RE IN (TEAM ${mine.team})` : ''}</span><button class="text-button" data-action="open-match" data-id="${m.matchId}">View match →</button></div>
    </article>`;
}
function emptyHtml(icon, title, sub, button = '') {
  return `<div class="empty"><img class="empty-ico" src="assets/${icon}.png" alt=""><strong>${title}</strong>${sub ? `<small>${sub}</small>` : ''}${button ? `<br>${button}` : ''}</div>`;
}
const skeletonHtml = (count = 3) => Array.from({ length: count }, () => '<div class="skeleton"></div>').join('');

/* ---------- matches list ---------- */
async function loadMatches({ silent = false } = {}) {
  if (state.gated) return;
  if (!silent) { state.matchesError = null; renderAllLists(); }
  try {
    const data = await api('GET', '/api/matches');
    state.matches = Array.isArray(data.matches) ? data.matches : [];
    state.matchesLoaded = true;
    state.matchesError = null;
  } catch (error) {
    if (!silent || !state.matchesLoaded) state.matchesError = error.message;
  }
  renderAllLists();
}
function renderAllLists() { renderMatches(); renderMyGames(); }
function renderHeroStats() {
  if (!state.matchesLoaded) return;
  const now = new Date();
  const open = state.matches.filter((m) => !m.cancelled && startOf(m) > now);
  let spots = 0; const players = new Set();
  for (const m of open) {
    spots += Math.max(0, 2 * m.playersPerTeam - m.teamAPlayers.length - m.teamBPlayers.length);
    [...m.teamAPlayers, ...m.teamBPlayers].forEach((p) => players.add(p.telegramId));
  }
  $('statMatches').textContent = open.length;
  $('statSpots').textContent = spots;
  $('statPlayers').textContent = players.size;
}

function errorPanelHtml(message) {
  return emptyHtml('i-whistle', 'Could not load matches.', esc(message), '<button class="text-button" data-action="retry-matches" style="margin-top:12px">Try again</button>');
}

function renderMatches() {
  const list = $('matchList');
  renderHeroStats();
  if (state.matchesError) { list.innerHTML = errorPanelHtml(state.matchesError); return; }
  if (!state.matchesLoaded) { list.innerHTML = skeletonHtml(3); return; }
  const matches = visibleMatches();
  if (!matches.length) {
    const what = state.filter === 'all' ? 'upcoming' : `upcoming ${state.filter} vs ${state.filter}`;
    list.innerHTML = emptyHtml('i-ball', `No ${what} matches yet.`, 'Create one and invite your friends.',
      '<button class="primary small" data-action="go-create" style="margin-top:14px">＋ Create a match</button>');
    return;
  }
  list.innerHTML = matches.map((m) => matchCardHtml(m)).join('');
}

/* ---------- my games ---------- */
function splitUpcomingPast(list) {
  const now = new Date();
  const upcoming = list.filter((m) => !m.cancelled && endOf(m) > now).sort((a, b) => startOf(a) - startOf(b));
  const past = list.filter((m) => m.cancelled || endOf(m) <= now).sort((a, b) => startOf(b) - startOf(a));
  return { upcoming, past };
}
function myGames() {
  const joined = state.matches.filter((m) => myEntry(m));
  const organizing = state.matches.filter((m) => m.organizerTelegramId === identity.id);
  return { joined: splitUpcomingPast(joined), organizing: splitUpcomingPast(organizing) };
}
function renderMyGames() {
  const list = $('myGamesList');
  if (state.matchesError) { list.innerHTML = errorPanelHtml(state.matchesError); return; }
  if (!state.matchesLoaded) { list.innerHTML = skeletonHtml(2); return; }
  const games = myGames();
  const tab = state.myTab;
  const countOf = (g) => g.upcoming.length + g.past.length;
  $('countJoined').textContent = countOf(games.joined);
  $('countOrganizing').textContent = countOf(games.organizing);
  document.querySelectorAll('#myTabs [data-mytab]').forEach((b) => b.classList.toggle('active', b.dataset.mytab === tab));

  const played = games.joined.past.filter((m) => !m.cancelled).length;
  $('myGamesSummary').textContent =
    `${games.joined.upcoming.length} upcoming · ${played} played · ${countOf(games.organizing)} organized`;

  const group = games[tab];
  if (!group.upcoming.length && !group.past.length) {
    list.innerHTML = tab === 'joined'
      ? emptyHtml('i-trophy', 'You haven’t joined any matches yet.', 'Pick a game and claim your position.', '<button class="text-button" data-action="go-matches" style="margin-top:12px">⚽ Find a match</button>')
      : emptyHtml('i-whistle', 'You aren’t organizing any matches yet.', 'Book a slot and invite your friends.', '<button class="text-button" data-action="go-create" style="margin-top:12px">＋ Create a match</button>');
    return;
  }
  const roleLine = (m) => {
    if (tab === 'organizing') return '👑 You organize this match';
    const mine = myEntry(m);
    return mine ? `✅ You: ${esc(mine.team === 'A' ? m.teamA : m.teamB)} · ${esc(mine.player.position)}` : '';
  };
  const section = (title, matches) => matches.length
    ? `<div class="list-heading">${title} <span>${matches.length}</span></div>${matches.map((m) => matchCardHtml(m, roleLine(m))).join('')}` : '';
  list.innerHTML = section('Upcoming', group.upcoming) + section('Past &amp; cancelled', group.past);
}

/* ---------- match detail ---------- */
async function openMatch(id, from) {
  state.returnScreen = from || (state.activeScreen === 'matchDetailScreen' ? state.returnScreen : state.activeScreen);
  const token = ++state.detailToken;
  state.currentMatch = null;
  $('matchDetail').innerHTML = '<div class="skeleton" style="height:220px;margin-bottom:12px"></div><div class="skeleton" style="height:320px"></div>';
  showScreen('matchDetailScreen');
  try {
    const data = await api('GET', `/api/matches/${id}`);
    if (token !== state.detailToken) return;
    state.currentMatch = data.match;
    resetJoinDraft();
    renderDetail();
  } catch (error) {
    if (token !== state.detailToken) return;
    $('matchDetail').innerHTML = `<div class="empty">Could not load this match.<br><small>${esc(error.message)}</small></div>`;
    if (error.status === 404) loadMatches({ silent: true });
  }
}

function backFromDetail() {
  state.detailToken++;
  const target = state.returnScreen === 'createScreen' ? 'matchesScreen' : state.returnScreen;
  showScreen(target);
  loadMatches({ silent: true });
}

async function reloadCurrentMatch() {
  const current = state.currentMatch;
  if (!current) return;
  const token = ++state.detailToken;
  try {
    const data = await api('GET', `/api/matches/${current.matchId}`);
    if (token !== state.detailToken) return;
    state.currentMatch = data.match;
    keepJoinDraftValid();
    renderDetail();
  } catch (error) {
    if (token !== state.detailToken) return;
    $('matchDetail').innerHTML = `<div class="empty">Could not refresh this match.<br><small>${esc(error.message)}</small><br><button class="text-button" data-action="reload-detail" style="margin-top:12px">Try again</button></div>`;
  }
}

async function refreshAfterAction() {
  await Promise.all([loadMatches({ silent: true }), reloadCurrentMatch()]);
}

function teamSize(m, team) { return (team === 'A' ? m.teamAPlayers : m.teamBPlayers).length; }
function resetJoinDraft() {
  const m = state.currentMatch;
  state.join = { team: null, position: state.profile?.mainPosition || null };
  if (m) state.join.team = ['A', 'B'].find((t) => teamSize(m, t) < m.playersPerTeam) || null;
}
function keepJoinDraftValid() {
  const m = state.currentMatch;
  if (!m) return;
  if (!state.join.team || teamSize(m, state.join.team) >= m.playersPerTeam) {
    state.join.team = ['A', 'B'].find((t) => teamSize(m, t) < m.playersPerTeam) || null;
  }
  if (!state.join.position) state.join.position = state.profile?.mainPosition || null;
}

function rosterRowHtml(p, m, canRemove) {
  const prof = p.profile;
  const name = prof?.displayName || 'Player';
  const meta = [prof?.username ? '@' + prof.username : '', prof?.university || ''].filter(Boolean).join(' · ');
  const positions = prof
    ? `Main ${prof.mainPosition}${prof.playablePositions.length ? ' · Can play ' + prof.playablePositions.join(', ') : ''}`
    : 'Profile unavailable';
  const tags = [
    p.telegramId === m.organizerTelegramId ? '<span class="tag org">Organizer</span>' : '',
    p.telegramId === identity.id ? '<span class="tag you">You</span>' : '',
  ].join('');
  return `
    <div class="roster-row">
      <img class="roster-avatar" src="${esc(safeImageUrl(prof?.photoUrl))}" alt="" referrerpolicy="no-referrer" onerror="this.onerror=null;this.src='assets/avatar-placeholder.svg'">
      <div class="roster-info"><div class="roster-name">${esc(name)} ${tags}</div>${meta ? `<small>${esc(meta)}</small>` : ''}<small>${esc(positions)}</small></div>
      <div class="roster-side"><strong class="pos-pill">${esc(p.position)}</strong>${canRemove ? `<button class="mini danger" data-action="remove-player" data-player="${esc(p.telegramId)}">Remove</button>` : ''}</div>
    </div>`;
}

function rosterHtml(m, team, canRemove) {
  const players = team === 'A' ? m.teamAPlayers : m.teamBPlayers;
  const name = team === 'A' ? m.teamA : m.teamB;
  const open = m.playersPerTeam - players.length;
  return `
    <div class="roster-block">
      <div class="roster-head"><strong><i class="team-dot ${team === 'A' ? 'a' : 'b'}"></i>${esc(name)}</strong><span>${players.length}/${m.playersPerTeam}</span></div>
      ${players.length ? players.map((p) => rosterRowHtml(p, m, canRemove)).join('') : '<div class="roster-empty">No players yet</div>'}
      ${open > 0 && players.length ? `<div class="roster-empty">${open} open ${open === 1 ? 'slot' : 'slots'}</div>` : ''}
    </div>`;
}

function joinPanelHtml(m) {
  if (!state.profile) {
    return `<div class="notice">Create your player profile before joining a match.<br><button class="text-button" data-action="go-profile" style="margin-top:10px">Set up profile</button></div>`;
  }
  const bothFull = teamSize(m, 'A') >= m.playersPerTeam && teamSize(m, 'B') >= m.playersPerTeam;
  if (bothFull) return '<div class="notice">Both teams are full.</div>';
  const teamButton = (t, name) => {
    const full = teamSize(m, t) >= m.playersPerTeam;
    return `<button class="choice${state.join.team === t ? ' selected' : ''}" data-action="pick-team" data-team="${t}" ${full ? 'disabled' : ''}><strong><i class="team-dot ${t === 'A' ? 'a' : 'b'}"></i>${esc(name)}</strong><span>${teamSize(m, t)}/${m.playersPerTeam}${full ? ' · full' : ''}</span></button>`;
  };
  const prof = state.profile;
  const chips = POSITIONS.map((pos) => {
    const cls = ['chip', pos === prof.mainPosition ? 'main' : (prof.playablePositions.includes(pos) ? 'available' : ''), state.join.position === pos ? 'selected' : ''].join(' ').trim();
    return `<button class="${cls}" data-action="pick-position" data-position="${pos}">${pos}</button>`;
  }).join('');
  return `
    <h3>Join this match</h3>
    <div class="join-label">Team</div><div class="choice-row">${teamButton('A', m.teamA)}${teamButton('B', m.teamB)}</div>
    <div class="join-label">Position for this match</div><div class="chip-row">${chips}</div>
    <p class="hint">Bright green = your main position, darker green = other positions you can play. You can pick any position.</p>
    <button class="primary full" data-action="join">⚽ Join this match</button>`;
}

function organizerPanelHtml(m) {
  return `
    <div class="panel org-panel">
      <div class="eyebrow"><img src="assets/i-whistle.png" alt="">ORGANIZER CONTROLS</div>
      <div class="org-block"><h4>Team names</h4>
        <div class="two-col"><label>Team A<input id="renameA" maxlength="60" value="${esc(m.teamA)}"></label><label>Team B<input id="renameB" maxlength="60" value="${esc(m.teamB)}"></label></div>
        <button class="text-button" data-action="rename">Save team names</button></div>
      <div class="org-block"><h4>Reschedule</h4>
        <label>Date<input type="date" id="reDate" value="${esc(toInputDate(m.date))}" min="${todayInputValue()}"></label>
        <div class="two-col"><label>Start<input type="time" id="reStart" value="${esc(m.startTime)}"></label><label>End<input type="time" id="reEnd" value="${esc(m.endTime)}"></label></div>
        <button class="text-button" data-action="reschedule">Reschedule match</button></div>
      <div class="org-block"><h4>Cancel</h4><p class="hint">Cancelling keeps the match visible as cancelled and frees the stadium slot.</p>
        <button class="mini danger wide" data-action="cancel">Cancel match</button></div>
    </div>`;
}

function canShare() { return Boolean(state.config?.botUsername); }
function matchLink(id) {
  const c = state.config;
  const base = c.miniAppShortName ? `https://t.me/${c.botUsername}/${c.miniAppShortName}` : `https://t.me/${c.botUsername}`;
  // Without a registered Mini App short name the invite goes through the bot (/start m<ID>),
  // which replies with a button that opens this match.
  return c.miniAppShortName ? `${base}?startapp=m${id}` : `${base}?start=m${id}`;
}

function renderDetail() {
  const m = state.currentMatch;
  if (!m) return;
  const status = matchStatus(m);
  const editable = isEditable(m);
  const isOrganizer = m.organizerTelegramId === identity.id;
  const mine = myEntry(m);
  const n = m.playersPerTeam;

  let actionHtml = '';
  if (!editable) {
    actionHtml = `<div class="notice">${m.cancelled ? 'This match was cancelled.' : 'This match has started or finished — registration is closed.'}</div>`;
  } else if (mine) {
    actionHtml = `<div class="notice ok">You’re registered for ${esc(mine.team === 'A' ? m.teamA : m.teamB)} as <strong>${esc(mine.player.position)}</strong>.</div>
      <button class="text-button wide" data-action="leave">Leave match</button>
      <p class="hint">You can leave until 3 hours before kickoff.</p>`;
  } else {
    actionHtml = joinPanelHtml(m);
  }
  if (editable && canShare()) {
    actionHtml += `<button class="text-button wide share-btn" data-action="share">📣 Invite friends</button>`;
  }

  const a = m.teamAPlayers.length, b = m.teamBPlayers.length;
  $('matchDetail').innerHTML = `
    <div class="detail-hero${m.cancelled ? ' is-cancelled' : ''}">
      <img src="assets/hero.jpg" alt="">
      <div class="eyebrow">MATCH #${m.matchId} · ${n} VS ${n}</div><h2>${esc(prettyDate(m))}</h2>
      <div class="detail-top"><h3><img src="assets/i-clock.png" alt="">${esc(m.startTime)}–${esc(m.endTime)}</h3><span class="status status-${status.key}">${status.label}</span></div>
      <div class="versus">
        <div class="side a"><img class="crest" src="assets/i-shield.png" alt=""><strong>${esc(m.teamA)}</strong><span>${a}/${n}</span></div>
        <div class="vs-big">VS</div>
        <div class="side b"><img class="crest" src="assets/i-shield.png" alt=""><strong>${esc(m.teamB)}</strong><span>${b}/${n}</span></div>
      </div>
      <p class="muted" style="text-align:center;margin:10px 0 0">👤 Organized by ${esc(organizerName(m))}</p>
    </div>
    <div class="panel${m.cancelled ? ' is-cancelled' : ''}">
      <h3 style="margin-top:0">Players</h3>
      ${rosterHtml(m, 'A', isOrganizer && editable)}
      ${rosterHtml(m, 'B', isOrganizer && editable)}
      <div class="action-area">${actionHtml}</div>
    </div>
    ${isOrganizer && editable ? organizerPanelHtml(m) : ''}`;
}

/* ---------- match actions ---------- */
async function doJoin(button) {
  const m = state.currentMatch;
  if (!m) return;
  if (!state.join.team) return toast('Choose a team first.', true);
  if (!state.join.position) return toast('Choose your position for this match.', true);
  await withBusy(button, async () => {
    const result = await api('POST', `/api/matches/${m.matchId}/join`, { team: state.join.team, position: state.join.position });
    toast(result.message || 'Joined match');
    await refreshAfterAction();
  });
}
async function doLeave(button) {
  const m = state.currentMatch;
  await withBusy(button, async () => {
    const result = await api('POST', `/api/matches/${m.matchId}/leave`, {});
    toast(result.message || 'Unregistered');
    await refreshAfterAction();
  });
}
async function doRename(button) {
  const m = state.currentMatch;
  const teamA = $('renameA').value.trim(), teamB = $('renameB').value.trim();
  if (!teamA || !teamB || teamA === teamB) return toast('Team names must be different and non-empty.', true);
  await withBusy(button, async () => {
    const result = await api('POST', `/api/matches/${m.matchId}/rename`, { teamA, teamB });
    toast(result.message || 'Team names updated');
    await refreshAfterAction();
  });
}
async function doReschedule(button) {
  const m = state.currentMatch;
  const date = $('reDate').value, start = $('reStart').value, end = $('reEnd').value;
  if (!date || !start || !end) return toast('Please complete the date and time.', true);
  const duration = minutesBetween(start, end);
  if (duration < 30 || duration > 90) return toast('Match duration must be 30–90 minutes.', true);
  await withBusy(button, async () => {
    const result = await api('POST', `/api/matches/${m.matchId}/reschedule`, { date: toApiDate(date), startTime: start, endTime: end });
    toast(result.message || 'Match rescheduled');
    await refreshAfterAction();
  });
}
async function doCancel(button) {
  const m = state.currentMatch;
  await withBusy(button, async () => {
    const result = await api('POST', `/api/matches/${m.matchId}/cancel`, {});
    toast(result.message || 'Match cancelled');
    await refreshAfterAction();
  });
}
async function doRemovePlayer(button, playerId) {
  const m = state.currentMatch;
  await withBusy(button, async () => {
    const result = await api('POST', `/api/matches/${m.matchId}/remove-player`, { playerTelegramId: playerId });
    toast(result.message || 'Player removed');
    await refreshAfterAction();
  });
}
async function doShare() {
  const m = state.currentMatch;
  if (!m || !canShare()) return;
  const link = matchLink(m.matchId);
  const text = `⚽ ${m.playersPerTeam} vs ${m.playersPerTeam} · ${prettyDate(m)} ${m.startTime}–${m.endTime}\n${m.teamA} vs ${m.teamB} — join the match!`;
  if (identity.source === 'telegram' && tg?.openTelegramLink) {
    try { tg.openTelegramLink(`https://t.me/share/url?url=${encodeURIComponent(link)}&text=${encodeURIComponent(text)}`); return; }
    catch (_) { /* fall through to copy */ }
  }
  try { await navigator.clipboard.writeText(link); toast('Invite link copied'); }
  catch (_) { toast(link); }
}

/* ---------- create match ---------- */
function syncFormatCards() {
  document.querySelectorAll('.fmt-card').forEach((c) => c.classList.toggle('active', c.dataset.format === $('format').value));
}
function prepareCreateForm() {
  const date = $('matchDate');
  date.min = todayInputValue();
  if (!date.value) date.value = dateInputValue(1);
  setFormError('createError', '');
}
async function createMatch() {
  setFormError('createError', '');
  const fail = (message) => { setFormError('createError', message); toast(message, true); };
  if (!state.profile) {
    toast('Create your profile before hosting a match.', true);
    showScreen('profileScreen');
    return;
  }
  const date = $('matchDate').value, start = $('startTime').value, end = $('endTime').value;
  const teamA = $('teamA').value.trim(), teamB = $('teamB').value.trim();
  if (!date || !start || !end) return fail('Please complete the date and time.');
  const duration = minutesBetween(start, end);
  if (duration < 30 || duration > 90) return fail('Match duration must be 30–90 minutes.');
  if (!teamA || !teamB || teamA === teamB) return fail('Team names must be different and non-empty.');
  const button = $('createMatchBtn');
  await withBusy(button, async () => {
    try {
      const result = await api('POST', '/api/matches', {
        date: toApiDate(date), startTime: start, endTime: end,
        playersPerTeam: Number($('format').value), teamA, teamB,
      });
      toast('Match created');
      await loadMatches({ silent: true });
      await openMatch(result.matchId, 'matchesScreen');
    } catch (error) {
      setFormError('createError', error.message);
      throw error;
    }
  });
}

/* ---------- profile ---------- */
async function loadProfile() {
  try {
    const data = await api('GET', '/api/profile');
    state.profile = data.profile;
  } catch (error) {
    state.profile = null;
    if (error.status !== 404 && !state.gated) toast(error.message, true);
  }
  initProfileEditor();
}

function initProfileEditor() {
  const p = state.profile;
  const tgName = tgUser ? [tgUser.first_name, tgUser.last_name].filter(Boolean).join(' ') : '';
  $('profileDisplayName').value = p?.displayName ?? tgName;
  const usernameInput = $('profileUsernameInput');
  const hint = $('usernameHint');
  if (verifiedLogin()) {
    // The username belongs to the Telegram account; the server takes it from the signed login data.
    const tgUsername = tgUser?.username || '';
    usernameInput.value = tgUsername;
    usernameInput.readOnly = true;
    usernameInput.placeholder = 'No Telegram username';
    hint.hidden = false;
    hint.textContent = tgUsername
      ? 'Your username comes from your Telegram account.'
      : 'You have no Telegram username — that’s fine. Your display name is shown to other players.';
  } else {
    usernameInput.value = p?.username ?? tgUser?.username ?? '';
    usernameInput.readOnly = false;
    hint.hidden = true;
  }
  $('profileUniversityInput').value = p?.university ?? '';
  state.pos = { main: p?.mainPosition || null, playable: new Set(p?.playablePositions || []) };
  renderPitch();
  renderProfileHeader();
}

function renderProfileHeader() {
  const p = state.profile;
  $('telegramId').textContent = identity.id;
  $('profileName').textContent = p?.displayName || 'New player';
  $('profileUsername').textContent = p
    ? (p.username ? '@' + p.username : (verifiedLogin() ? 'No Telegram username' : 'No username set'))
    : 'Fill in your details below to create your profile';
  $('profileUniversityFact').textContent = p?.university || 'Not added';
  const photo = safeImageUrl(p?.photoUrl || tgUser?.photo_url);
  $('profileAvatar').src = photo; $('topAvatar').src = photo;
}

function renderPitch() {
  document.querySelectorAll('#positionPitch .position').forEach((button) => {
    const pos = button.dataset.position;
    button.classList.toggle('main', state.pos.main === pos);
    button.classList.toggle('available', state.pos.playable.has(pos));
  });
}

function cyclePosition(pos) {
  if (state.pos.main === pos) { state.pos.main = null; }                       // main -> clear
  else if (state.pos.playable.has(pos)) {                                      // can play -> main
    state.pos.playable.delete(pos);
    if (state.pos.main) state.pos.playable.add(state.pos.main);                // old main becomes "can play"
    state.pos.main = pos;
  } else { state.pos.playable.add(pos); }                                      // none -> can play
  renderPitch();
}

async function saveProfile() {
  setFormError('profileError', '');
  const fail = (message) => { setFormError('profileError', message); toast(message, true); };
  const displayName = $('profileDisplayName').value.trim();
  if (!displayName) return fail('Please enter a display name.');
  if ([...displayName].length > 60) return fail('Display name can be at most 60 characters.');
  if (!state.pos.main) return fail('Choose one main position on the pitch (tap a position twice).');
  const body = {
    displayName,
    username: $('profileUsernameInput').value.trim().replace(/^@+/, ''),
    university: $('profileUniversityInput').value.trim(),
    mainPosition: state.pos.main,
    playablePositions: [...state.pos.playable].filter((p) => p !== state.pos.main),
  };
  // Only unverified (development) mode sends a photo; with real login the server uses Telegram's own.
  if (!verifiedLogin() && tgUser?.photo_url) body.photoUrl = tgUser.photo_url;
  await withBusy($('saveProfileBtn'), async () => {
    try {
      const wasNew = !state.profile;
      const result = await api('PUT', '/api/profile', body);
      state.profile = result.profile;
      initProfileEditor();
      toast(wasNew ? 'Profile created' : 'Profile saved');
      await refreshAfterAction();
    } catch (error) {
      setFormError('profileError', error.message);
      throw error;
    }
  });
}

/* ---------- demo data (development only) ---------- */
const DEMO_PLAYERS = [
  ['9001', 'Aziz Karimov', 'aziz_k', 'CAU', 'CM', ['CDM', 'AM']],
  ['9002', 'Bobur Rakhimov', 'bobur_r', 'CAU', 'GK', []],
  ['9003', 'Dilshod Aliyev', 'dilshod_a', 'WIUT', 'CB', ['LB', 'RB']],
  ['9004', 'Eldor Yusupov', 'eldor_y', 'CAU', 'LW', ['RW', 'CF']],
  ['9005', 'Farrukh Nazarov', 'farrukh_n', 'TUIT', 'CF', ['AM']],
  ['9006', 'Jasur Tursunov', 'jasur_t', 'CAU', 'RB', ['CB']],
  ['9007', 'Kamol Saidov', '', 'CAU', 'CDM', ['CM']],
  ['9008', 'Laziz Umarov', 'laziz_u', 'Inha', 'LB', ['LW']],
  ['9009', 'Murod Ismoilov', 'murod_i', 'CAU', 'CM', ['AM', 'CDM']],
  ['9010', 'Nodir Abdullaev', 'nodir_a', 'WIUT', 'RW', ['LW', 'CF']],
  ['9011', 'Otabek Hamidov', 'otabek_h', 'CAU', 'CB', ['CDM']],
  ['9012', 'Rustam Qodirov', '', 'TUIT', 'AM', ['CM']],
  ['9013', 'Sardor Mirzaev', 'sardor_m', 'CAU', 'CF', ['RW']],
  ['9014', 'Timur Ergashev', 'timur_e', 'Inha', 'GK', ['CB']],
];
const DEMO_MATCHES = [
  { org: '9001', day: 1, start: '17:00', end: '18:00', n: 7, a: 'Blue Tigers', b: 'Red Wolves', countA: 5, countB: 4 },
  { org: '9002', day: 1, start: '18:00', end: '19:00', n: 11, a: 'Falcons', b: 'United', countA: 6, countB: 4 },
  { org: '9003', day: 2, start: '19:00', end: '20:00', n: 7, a: 'Campus Lions', b: 'Night Owls', countA: 7, countB: 6 },
  { org: '9004', day: 3, start: '16:00', end: '17:00', n: 7, a: 'Engineers', b: 'Developers', countA: 3, countB: 2 },
  { org: '9001', day: 4, start: '18:30', end: '19:30', n: 11, a: 'North Stand', b: 'South Stand', countA: 2, countB: 1 },
];

async function seedDemoData(button) {
  await withBusy(button, async () => {
    const mainOf = new Map();
    for (const [id, displayName, username, university, mainPosition, playablePositions] of DEMO_PLAYERS) {
      await api('PUT', '/api/profile', { displayName, username, university, mainPosition, playablePositions }, { asUser: id });
      mainOf.set(id, mainPosition);
    }
    let created = 0;
    for (const [index, spec] of DEMO_MATCHES.entries()) {
      const when = new Date(); when.setDate(when.getDate() + spec.day);
      const date = `${String(when.getDate()).padStart(2, '0')}/${String(when.getMonth() + 1).padStart(2, '0')}/${when.getFullYear()}`;
      let matchId;
      try {
        const result = await api('POST', '/api/matches', {
          date, startTime: spec.start, endTime: spec.end, playersPerTeam: spec.n, teamA: spec.a, teamB: spec.b,
        }, { asUser: spec.org });
        matchId = result.matchId; created++;
      } catch (_) { continue; }   // slot already taken (demo data loaded before)
      const others = DEMO_PLAYERS.map((p) => p[0]).filter((id) => id !== spec.org);
      const rotated = others.slice(index * 3 % others.length).concat(others.slice(0, index * 3 % others.length));
      const order = [spec.org, ...rotated];
      const teamA = order.slice(0, spec.countA), teamB = order.slice(spec.countA, spec.countA + spec.countB);
      for (const [team, ids] of [['A', teamA], ['B', teamB]]) {
        for (const id of ids) {
          await api('POST', `/api/matches/${matchId}/join`, { team, position: mainOf.get(id) }, { asUser: id });
        }
      }
    }
    toast(created ? `Demo data loaded: ${DEMO_PLAYERS.length} players, ${created} matches` : 'Demo data was already loaded');
    await loadMatches({ silent: true });
  });
}

/* ---------- wiring ---------- */
// Profile photos come from Telegram's servers and can fail to load; never show a broken-image icon.
for (const img of [$('topAvatar'), $('profileAvatar')]) {
  img.referrerPolicy = 'no-referrer';
  img.addEventListener('error', () => {
    if (!img.src.endsWith('assets/avatar-placeholder.svg')) img.src = 'assets/avatar-placeholder.svg';
  });
}
document.addEventListener('click', (event) => {
  const target = event.target.closest('[data-action]');
  if (!target || target.disabled) return;
  const action = target.dataset.action;
  switch (action) {
    case 'open-match': openMatch(Number(target.dataset.id)); break;
    case 'retry-matches': loadMatches(); break;
    case 'reload-detail': reloadCurrentMatch(); break;
    case 'go-profile': showScreen('profileScreen'); break;
    case 'go-matches': showScreen('matchesScreen'); break;
    case 'go-create': showScreen('createScreen'); prepareCreateForm(); break;
    case 'pick-team':
      state.join.team = target.dataset.team;
      document.querySelectorAll('[data-action="pick-team"]').forEach((b) => b.classList.toggle('selected', b === target));
      break;
    case 'pick-position':
      state.join.position = target.dataset.position;
      document.querySelectorAll('[data-action="pick-position"]').forEach((b) => b.classList.toggle('selected', b === target));
      break;
    case 'join': doJoin(target); break;
    case 'leave': confirmThen(target, 'Tap again to leave', () => doLeave(target)); break;
    case 'rename': doRename(target); break;
    case 'reschedule': doReschedule(target); break;
    case 'cancel': confirmThen(target, 'Tap again to cancel match', () => doCancel(target)); break;
    case 'remove-player': confirmThen(target, 'Confirm?', () => doRemovePlayer(target, target.dataset.player)); break;
    case 'share': doShare(); break;
    default: break;
  }
});

document.querySelectorAll('.nav-item').forEach((b) => b.addEventListener('click', () => {
  showScreen(b.dataset.screen);
  if (b.dataset.screen === 'matchesScreen' || b.dataset.screen === 'myGamesScreen') loadMatches({ silent: true });
  if (b.dataset.screen === 'createScreen') prepareCreateForm();
}));
document.querySelectorAll('#myTabs [data-mytab]').forEach((b) => b.addEventListener('click', () => {
  state.myTab = b.dataset.mytab; renderMyGames();
}));
$('profileShortcut').addEventListener('click', () => showScreen('profileScreen'));
$('createShortcut').addEventListener('click', () => { showScreen('createScreen'); prepareCreateForm(); });
$('backToMatches').addEventListener('click', backFromDetail);
if (tg?.BackButton) { try { tg.BackButton.onClick(backFromDetail); } catch (_) { /* ignore */ } }
$('refreshMatches').addEventListener('click', () => loadMatches());
$('createMatchBtn').addEventListener('click', createMatch);
$('format').addEventListener('change', syncFormatCards);
document.querySelectorAll('.fmt-card').forEach((c) => c.addEventListener('click', () => {
  $('format').value = c.dataset.format; syncFormatCards(); hapticTick();
}));
$('saveProfileBtn').addEventListener('click', saveProfile);
$('gateRetry').addEventListener('click', () => location.reload());
document.querySelectorAll('#positionPitch .position').forEach((b) => b.addEventListener('click', () => cyclePosition(b.dataset.position)));
document.querySelectorAll('.filter[data-filter]').forEach((b) => b.addEventListener('click', () => {
  state.filter = b.dataset.filter;
  document.querySelectorAll('.filter[data-filter]').forEach((x) => x.classList.toggle('active', x === b));
  renderMatches();
}));

// Light polling so rosters stay fresh; only while a list is on screen.
const listScreens = ['matchesScreen', 'myGamesScreen'];
setInterval(() => {
  if (document.visibilityState === 'visible' && listScreens.includes(state.activeScreen)) loadMatches({ silent: true });
}, POLL_MS);
document.addEventListener('visibilitychange', () => {
  if (document.visibilityState === 'visible' && listScreens.includes(state.activeScreen)) loadMatches({ silent: true });
});

/* ---------- start ---------- */
function applyConfig() {
  const cfg = state.config;
  $('modeBanner').hidden = cfg.authMode === 'telegram';
  // Development tools: account switcher + demo data, only where unverified identities are accepted.
  const devTools = identity.source === 'dev' && cfg.devIdentityAllowed;
  $('devBox').hidden = !devTools;
  if (devTools) $('devIdInput').value = identity.id;
}

function openDeepLink() {
  const fromTelegram = /^m(\d+)$/.exec(startParam);
  const fromHash = /^#match-(\d+)$/.exec(location.hash);
  const fromQuery = /^(\d+)$/.exec(new URLSearchParams(location.search).get('match') || '');
  const id = Number((fromTelegram || fromQuery || fromHash || [])[1]);
  if (id > 0) openMatch(id, 'matchesScreen');
}

async function start() {
  renderProfileHeader();
  prepareCreateForm();
  renderAllLists();
  try { state.config = await api('GET', '/api/config'); }
  catch (error) { showGate('offline', error.message); return; }
  applyConfig();
  if (state.config.authMode === 'telegram' && !state.config.devIdentityAllowed && identity.source !== 'telegram') {
    showGate('open-in-telegram');
    return;
  }
  await loadProfile();
  if (state.gated) return;
  await loadMatches();
  if (!state.gated) openDeepLink();
}

if (identity.source === 'dev') {
  $('devSwitchBtn').addEventListener('click', () => {
    const value = $('devIdInput').value.trim();
    if (!/^[0-9A-Za-z_-]{1,20}$/.test(value)) return toast('Use 1–20 letters, digits, - or _.', true);
    storageSet('cf_dev_id', value);
    location.reload();
  });
  $('demoBtn').addEventListener('click', () => seedDemoData($('demoBtn')));
}

start();
