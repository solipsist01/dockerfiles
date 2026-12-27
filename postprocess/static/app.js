'use strict';
const $ = s => document.querySelector(s);
function el(tag, props, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props || {})) {
    if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (k === 'class') e.className = v;
    else if (k in e) e[k] = v;
    else e.setAttribute(k, v);
  }
  e.append(...kids.flat().filter(x => x !== null && x !== undefined && x !== false));
  return e;
}
async function api(path, body) {
  const r = await fetch('/api/' + path, body === undefined ? {} :
    {method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify(body)});
  let d;
  try { d = await r.json(); } catch { throw new Error('De server geeft geen antwoord. Misschien moet je opnieuw inloggen.'); }
  if (!r.ok) throw new Error(d.error || 'Er ging iets mis');
  return d;
}
let toastTimer;
function toast(t) {
  $('#toast').textContent = t; $('#toast').hidden = false;
  clearTimeout(toastTimer); toastTimer = setTimeout(() => $('#toast').hidden = true, 5000);
}
const attempt = fn => async (...a) => { try { await fn(...a); } catch (e) { toast(e.message); } };

const LANG = new Intl.DisplayNames(['nl'], {type: 'language'});
const OLD = {dut: 'nl', fre: 'fr', ger: 'de', gre: 'el', chi: 'zh', cze: 'cs', rum: 'ro', slo: 'sk', may: 'ms', per: 'fa', ice: 'is', baq: 'eu', alb: 'sq', arm: 'hy', geo: 'ka', mac: 'mk', bur: 'my', wel: 'cy'};
function lang(t) {
  const code = t.ietf && t.ietf !== 'und' ? t.ietf : (OLD[t.lang] || t.lang);
  if (!code || code === 'und') return t.dutch ? 'Nederlands' : 'Onbekende taal';
  try { const n = LANG.of(code); return n[0].toUpperCase() + n.slice(1); } catch { return code; }
}
const num = (n, d) => n.toLocaleString('nl-NL', {minimumFractionDigits: d, maximumFractionDigits: d});
const size = b => b >= 1e9 ? num(b / 1e9, 1) + ' GB' : b >= 1e6 ? num(b / 1e6, 0) + ' MB' : num(b / 1e3, 0) + ' kB';
const clock = t => new Date(t * 1000).toLocaleTimeString('nl-NL', {hour: '2-digit', minute: '2-digit'});
function wait(s) {
  s = Math.max(0, Math.round(s));
  if (s < 60) return s + ' s';
  if (s < 3600) return Math.floor(s / 60) + ' min ' + String(s % 60).padStart(2, '0') + ' s';
  return Math.floor(s / 3600) + ' u ' + String(Math.floor(s % 3600 / 60)).padStart(2, '0') + ' min';
}
const day = t => {
  const d = new Date(t * 1000);
  return (d.toDateString() === new Date().toDateString() ? 'vandaag' : d.toLocaleDateString('nl-NL', {day: 'numeric', month: 'short'})) + ' ' + clock(t);
};

let state = null, films = null, filmsKey = '', jobsKey = '', open = null;
const choice = new Map();     // pad -> gekozen opties, blijft staan als de lijst ververst

function opts(f) {
  if (!choice.has(f.path)) choice.set(f.path, {dest: state.config.dests[0]?.path, srt: true, force: false,
    drop: new Set(f.info.tracks.filter(t => t.image).map(t => t.id))});
  const o = choice.get(f.path);
  if (!state.config.dests.some(d => d.path === o.dest)) o.dest = state.config.dests[0]?.path;
  return o;
}

/* ---- films ---- */
function tags(f) {
  if (!f.info) return [el('span', {class: 'tag'}, 'Uitlezen…')];
  if (f.info.error) return [el('span', {class: 'tag bad'}, f.info.error)];
  const subs = f.info.tracks.filter(t => t.type === 'subtitles'), nl = subs.filter(t => t.dutch), out = [];
  if (nl.length) out.push(el('span', {class: 'tag good'}, '✓ Nederlandse ondertitel ingebouwd' + (nl.every(t => t.image) ? ' (als plaatjes)' : '')));
  if (f.srt) out.push(el('span', {class: 'tag good'}, '+ losse .nl.srt gevonden'));
  if (!nl.length && !f.srt) out.push(el('span', {class: 'tag bad'}, 'Geen Nederlandse ondertitel'));
  const rest = subs.length - nl.length;
  if (rest) out.push(el('span', {class: 'tag'}, rest + (nl.length ? ' andere' : '') + ' ondertitel' + (rest > 1 ? 's' : '')));
  else if (!subs.length) out.push(el('span', {class: 'tag'}, 'Geen ingebouwde ondertitels'));
  if (f.writing) out.push(el('span', {class: 'tag'}, 'Wordt nog geschreven'));
  return out;
}
function describe(f) {
  const p = [size(f.size)], tr = f.info?.tracks || [];
  if (f.info?.duration) p.push(wait(f.info.duration).replace(/ \d+ s$/, ''));
  const v = tr.find(t => t.type === 'video');
  if (v) p.push([v.dims, v.codec].filter(Boolean).join(' '));
  const a = tr.filter(t => t.type === 'audio').map(t => lang(t) === 'Onbekende taal' ? t.codec : lang(t));
  if (a.length) p.push('geluid: ' + [...new Set(a)].slice(0, 4).join(', '));
  if (f.folder) p.push(f.folder);
  return p.join(' · ');
}
function panel(f) {
  const o = opts(f), subs = f.info.tracks.filter(t => t.type === 'subtitles'), nl = subs.some(t => t.dutch);
  const root = el('div', {class: 'panel'}), warn = el('div'), actions = el('div', {class: 'actions'});
  const list = el('div', {class: 'subs'});
  for (const t of [...subs].sort((a, b) => b.dutch - a.dutch)) {
    const row = el('label', {class: 'check' + (o.drop.has(t.id) ? ' off' : '')},
      el('input', {type: 'checkbox', checked: !o.drop.has(t.id), onchange: e => {
        e.target.checked ? o.drop.delete(t.id) : o.drop.add(t.id);
        row.classList.toggle('off', !e.target.checked); update();
      }}),
      el('span', {}, el('span', {}, lang(t)), ' ', el('span', {class: 'dim'},
        [t.name, t.codec, t.forced && 'geforceerd', t.default && 'standaard'].filter(Boolean).join(' · '))));
    list.append(row);
  }
  root.append(el('h3', {}, 'Ingebouwde ondertitels'),
    subs.length ? list : el('p', {class: 'hint'}, 'Er zitten geen ondertitels in dit bestand.'),
    subs.length ? el('p', {class: 'hint'}, 'Zonder vinkje wordt de ondertitel bij het verwerken weggehaald. Ondertitels als plaatjes (PGS, VobSub) staan standaard uit.') : '');
  const check = (key, text) => el('label', {class: 'check'},
    el('input', {type: 'checkbox', checked: o[key], onchange: e => { o[key] = e.target.checked; update(); }}), el('span', {}, text));
  root.append(el('div', {class: 'options'},
    el('label', {}, 'Naar ', el('select', {onchange: e => { o.dest = e.target.value; update(); }},
      state.config.dests.map(d => el('option', {value: d.path, selected: d.path === o.dest}, d.name)))),
    f.srt && check('srt', `Voeg ${f.srt} toe als Nederlandse ondertitel`),
    check('force', 'Daarna meteen transcoden in Tdarr, zonder wachttijd')), warn, actions);

  let turn = 0;
  async function update() {
    const mine = ++turn;
    const remux = o.drop.size || (f.srt && o.srt) || !f.name.toLowerCase().endsWith('.mkv');
    const move = {action: 'move', label: 'Alleen verplaatsen'}, proc = {action: 'process', label: 'Verwerken'};
    const buttons = nl ? [move, proc] : [proc, move];
    warn.replaceChildren(); actions.replaceChildren();
    if (!o.dest) { warn.append(el('p', {class: 'alert'}, 'Voeg eerst een bestemming toe onder Mappen.')); return; }
    let checks;
    try {
      checks = await Promise.all(buttons.map(b => api('check?' + new URLSearchParams({path: f.path, dest: o.dest, action: b.action}))));
    } catch (e) { if (mine === turn) warn.append(el('p', {class: 'alert'}, e.message)); return; }
    if (mine !== turn) return;
    const say = (t, bad) => warn.append(el('p', {class: bad ? 'alert' : 'hint'}, t));
    say(remux ? 'Verwerken maakt een nieuw mkv-bestand en verplaatst dat. Alleen verplaatsen laat de film precies zoals hij is.'
      : 'Er valt niets te verwerken: de film wordt in beide gevallen alleen verplaatst.');
    if (subs.some(t => t.dutch && o.drop.has(t.id)) && !subs.some(t => t.dutch && !o.drop.has(t.id)) && !(f.srt && o.srt))
      say('Let op: met Verwerken raak je de enige Nederlandse ondertitel kwijt.', true);
    if (checks[0].library === null) say('Tdarr heeft geen bibliotheek voor deze map, dus daar wordt de film niet getranscodeerd.');
    const clash = checks.find(c => c.exists);
    if (clash) say(`Op de bestemming staat al ${clash.target.split('/').pop()} (${size(clash.exists_size)}).`, true);
    buttons.forEach((b, i) => {
      const c = checks[i];
      if (c.same && b.action === 'move') return;
      if (!remux && b.action === 'process') return;
      actions.append(el('button', {class: actions.childElementCount ? 'quiet' : 'primary', disabled: f.writing, onclick: attempt(async e => {
        if (c.exists && !confirm(`${c.target.split('/').pop()} bestaat al op de bestemming. Vervangen door deze film?`)) return;
        e.target.disabled = true;
        try {
          await api('jobs', {path: f.path, action: b.action, dest: o.dest, drop: [...o.drop], srt: o.srt, force: o.force, overwrite: c.exists});
        } catch (x) { e.target.disabled = false; throw x; }
        open = null; await refresh(); await loadFilms();
      })}, b.label + (c.exists ? ' en vervangen' : '')));
    });
    if (f.writing) say('Dit bestand wordt nog geschreven. Wacht tot het klaar is.');
  }
  update();
  return root;
}
function drawFilms() {
  if (!films || !state) return;
  const q = $('#search').value.trim().toLowerCase(), key = JSON.stringify([films, q, open, state.config]);
  if (key === filmsKey) return;
  filmsKey = key;
  const y = $('.panel .subs')?.scrollTop;
  $('#films').replaceChildren(...films.flatMap(g => {
    const list = g.films.filter(f => !f.job && (f.path.toLowerCase().includes(q)));
    return [el('h2', {}, g.name, el('small', {}, list.length + (list.length === 1 ? ' film' : ' films'))),
      !g.exists ? el('p', {class: 'alert'}, `De map ${g.path} bestaat niet (meer).`) :
      !list.length ? el('p', {class: 'empty'}, q ? 'Niets gevonden.' : 'Hier staan geen films klaar.') : '',
      ...list.map(f => {
        const ready = f.info && !f.info.error, isOpen = open === f.path && ready;
        return el('article', {class: 'card film'},
          el('button', {class: 'row', 'aria-expanded': String(isOpen), disabled: !ready, onclick: () => { open = isOpen ? null : f.path; drawFilms(); }},
            el('div', {class: 'name'}, f.name), el('div', {class: 'meta'}, describe(f)), el('div', {class: 'tags'}, tags(f))),
          isOpen && panel(f));
      })];
  }));
  if (!films.length) $('#films').append(el('p', {class: 'empty'}, 'Voeg onder Mappen een map toe waar je films klaarstaan.'));
  if (y && $('.panel .subs')) $('.panel .subs').scrollTop = y;
}

/* ---- opdrachten ---- */
function tdarrTag(j) {
  const t = j.tdarr;
  if (!t) return ['Tdarr wordt nagekeken…', ''];
  const lib = t.library ? ` (${t.library})` : '';
  switch (t.state) {
    case 'nolib': return ['Tdarr heeft geen bibliotheek voor deze map', ''];
    case 'missing': return ['Het bestand staat er niet meer', 'bad'];
    case 'unseen': return [j.force ? 'Aangemeld bij Tdarr, wacht op bevestiging…' : 'Tdarr heeft hem nog niet opgemerkt…', ''];
    case 'hold': return [j.force ? 'Wordt naar voren gehaald in Tdarr…' : `✓ Staat in Tdarr${lib}, begint niet vóór ${day(t.until)}`, 'good'];
    case 'queued': return [t.bumped ? `✓ Vooraan in de Tdarr-wachtrij${lib}` : `✓ In de Tdarr-wachtrij${lib}`, 'good'];
    case 'busy': return [`Tdarr is aan het transcoden: ${num(+t.pct || 0, 0)}%${/\d/.test(t.eta) ? ', nog ' + t.eta : ''}`, 'good'];
    case 'done': return ['✓ Getranscodeerd' + (t.old && t.new ? `: ${num(t.old, 1)} → ${num(t.new, 1)} GB` : ''), 'good'];
    case 'notneeded': return ['✓ Transcoden is niet nodig volgens Tdarr', 'good'];
    case 'error': return ['Transcoden is mislukt in Tdarr', 'bad'];
  }
  return ['', ''];
}
const PHASE = {lezen: 'Uitlezen', muxen: 'Nieuw bestand maken', controleren: 'Controleren en wegschrijven', verplaatsen: 'Verplaatsen', 'kopiëren': 'Kopiëren naar andere schijf'};
const post = (id, what) => attempt(async () => { await api(`jobs/${id}/${what}`, {}); await refresh(); if (what !== 'force') loadFilms(); });
function activeCard(j) {
  return el('article', {class: 'card job', id: 'job-' + j.id},
    el('div', {class: 'top'},
      el('div', {}, el('div', {class: 'name'}, j.name), el('div', {class: 'meta'}, (j.action === 'move' ? 'Verplaatsen' : 'Verwerken') + ' naar ' + j.dest_name)),
      el('div', {class: 'btns'}, el('button', {class: 'quiet', onclick: post(j.id, 'cancel')}, 'Annuleren'))),
    el('div', {class: 'bar', role: 'progressbar', 'aria-label': 'Voortgang'}, el('i')),
    el('div', {class: 'nums'}, el('span', {class: 'left'}), el('span', {class: 'right'})));
}
function progress(j) {
  const c = document.getElementById('job-' + j.id); if (!c) return;
  const measured = ['muxen', 'kopiëren'].includes(j.phase) && j.done > 0, pct = measured ? Math.min(100, j.done / j.total * 100) : 0;
  c.querySelector('.bar').classList.toggle('idle', j.state === 'running' && !measured);
  c.querySelector('.bar').setAttribute('aria-valuenow', Math.round(pct));
  c.querySelector('.bar i').style.width = pct + '%';
  c.querySelector('.left').replaceChildren(...(j.state === 'queued' ? ['Wacht op zijn beurt'] :
    [PHASE[j.phase] || 'Beginnen', ...(measured ? [' ', el('b', {}, num(pct, 0) + '%'), ` ${size(j.done)} van ${size(j.total)}`] : [])]));
  c.querySelector('.right').textContent = measured && j.eta !== null ? `nog ${wait(j.eta)} · ${num(j.speed / 1e6, 0)} MB/s` : '';
}
function historyCard(j) {
  const [text, kind] = j.state === 'done' ? tdarrTag(j) : [j.state === 'cancelled' ? 'Geannuleerd, de film is niet veranderd' : 'Mislukt', j.state === 'error' ? 'bad' : ''];
  const canForce = j.state === 'done' && !j.force && (!j.tdarr || ['unseen', 'hold', 'error'].includes(j.tdarr.state) || (j.tdarr.state === 'queued' && !j.tdarr.bumped));
  return el('article', {class: 'card job'},
    el('div', {class: 'top'},
      el('div', {}, el('div', {class: 'name'}, j.state === 'done' ? j.target.split('/').pop() : j.name),
        el('div', {class: 'meta'}, [j.state === 'done' && 'Staat in ' + j.dest_name, day(j.finished), ...j.notes].filter(Boolean).join(' · '))),
      el('div', {class: 'btns'},
        canForce && el('button', {class: 'primary', onclick: post(j.id, 'force')}, j.tdarr?.state === 'error' ? 'Opnieuw transcoden' : 'Nu transcoden'),
        el('button', {class: 'quiet', title: 'Haalt alleen deze regel weg, niet de film', onclick: post(j.id, 'remove')}, 'Uit lijst'))),
    j.error && el('p', {class: 'alert'}, j.error),
    el('div', {class: 'tags'}, el('span', {class: 'tag ' + kind}, text)));
}
function drawJobs() {
  const live = j => j.state === 'queued' || j.state === 'running';
  const active = state.jobs.filter(live).reverse(), old = state.jobs.filter(j => !live(j));
  const key = JSON.stringify([active.map(j => j.id), old]);
  if (key !== jobsKey) {
    jobsKey = key;
    $('#active').replaceChildren(...active.map(activeCard));
    $('#history').replaceChildren(...old.map(historyCard));
    $('#active-section').hidden = !active.length;
    $('#history-section').hidden = !old.length;
  }
  active.forEach(progress);
  const run = active.find(j => j.state === 'running');
  document.title = run && run.phase === 'muxen' ? `${Math.round(run.done / run.total * 100)}% Postprocess` : 'Postprocess';
}
function banner(t) { $('#alert').hidden = !t; $('#alert').textContent = t || ''; }
let doneSeen = null;
async function refresh() {
  state = await api('state');
  banner(state.tdarr_error);
  drawJobs(); drawFilms();
  const n = state.jobs.filter(j => j.finished).length;
  if (doneSeen !== null && n !== doneSeen) loadFilms().catch(() => {});
  doneSeen = n;
}
async function loadFilms() { films = await api('films'); drawFilms(); return films.some(g => g.films.some(f => !f.info)); }
async function loopState() {
  if (!document.hidden) try { await refresh(); } catch (e) { banner(e.message === 'Failed to fetch' ? 'Geen verbinding met de server.' : e.message); }
  setTimeout(loopState, state?.jobs.some(j => j.state === 'running' || j.state === 'queued') ? 1000 : 4000);
}
async function loopFilms() {
  let soon = false;
  if (!document.hidden) try { soon = await loadFilms(); } catch {}
  setTimeout(loopFilms, soon || !films ? 1500 : 15000);
}
$('#search').addEventListener('input', drawFilms);

/* ---- mappen ---- */
let draft, pickFor;
function drawSettings() {
  for (const kind of ['sources', 'dests']) $('#' + kind).replaceChildren(...draft[kind].map((r, i) => el('div', {class: 'map'},
    el('input', {type: 'text', value: r.name, 'aria-label': 'Naam', oninput: e => r.name = e.target.value}),
    el('span', {class: 'path'}, r.path),
    i > 0 && el('button', {type: 'button', class: 'quiet', title: 'Omhoog', 'aria-label': 'Omhoog', onclick: () => { draft[kind].splice(i - 1, 0, draft[kind].splice(i, 1)[0]); drawSettings(); }}, '↑'),
    el('button', {type: 'button', class: 'quiet', onclick: () => { draft[kind].splice(i, 1); drawSettings(); }}, 'Weghalen'))));
}
$('#open-settings').onclick = () => {
  if (!state) return;
  draft = JSON.parse(JSON.stringify(state.config));
  $('#cleanup').checked = draft.cleanup; $('#settings-error').hidden = true;
  drawSettings(); $('#settings').showModal();
};
$('#save-settings').onclick = async () => {
  try {
    await api('config', {...draft, cleanup: $('#cleanup').checked});
    $('#settings').close(); await refresh(); await loadFilms(); toast('Mappen opgeslagen');
  } catch (e) { $('#settings-error').textContent = e.message; $('#settings-error').hidden = false; }
};
let here;
const go = attempt(async path => {
  here = await api('browse' + (path ? '?' + new URLSearchParams({path}) : ''));
  $('#browse-path').textContent = here.path;
  $('#browse-list').replaceChildren(
    ...(here.parent ? [el('button', {type: 'button', onclick: () => go(here.parent)}, '← Terug')] : []),
    ...here.dirs.map(d => el('button', {type: 'button', onclick: () => go(here.path + '/' + d)}, d)));
  $('#browse-list').scrollTop = 0;
});
document.querySelectorAll('[data-add]').forEach(b => b.onclick = async () => { pickFor = b.dataset.add; await go(); $('#browser').showModal(); });
$('#browse-close').onclick = () => $('#browser').close();
$('#browse-pick').onclick = () => {
  if (!draft[pickFor].some(r => r.path === here.path)) draft[pickFor].push({name: here.path.split('/').pop(), path: here.path});
  $('#browser').close(); drawSettings();
};
loopState(); loopFilms();
