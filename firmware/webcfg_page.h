// The settings page served by webcfg.cpp: one self-contained HTML document.
// It loads the settings from /api/state and builds the form from them, so a
// new setting in cfg.cpp shows up here without changes (under "Advanced",
// until it gets a place and a label in LAYOUT / LABEL below).
#pragma once
#include <Arduino.h>

static const char WEBCFG_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="robots" content="noindex">
<title>Homelab Display settings</title>
<style>
:root{--line:#262626;--text:#e6e6e6;--muted:#8a8a8a;--ok:#c0ff00;--warn:#ffb000;--crit:#ff2800}
*{box-sizing:border-box}
body{margin:0;background:#000;color:var(--text);font:15px/1.45 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;padding-bottom:96px}
header,main{max-width:640px;margin:0 auto;padding:0 12px}
header{padding-top:18px}
h1{font-size:18px;margin:0}
h1 b{color:var(--ok)}
.sub{color:var(--muted);font-size:13px}
#status.warn{color:var(--warn)}
section{background:#0d0d0d;border:1px solid var(--line);border-radius:12px;padding:14px;margin:12px 0}
h2{font-size:15px;margin:0 0 6px;color:var(--ok)}
h2:before{content:"$ ";color:var(--muted)}
.note{color:var(--muted);font-size:13px;margin:0 0 6px}
label{display:block;margin:14px 0 4px}
.help{color:var(--muted);font-size:12px;margin-top:3px}
input,select,button{font:inherit;color:var(--text)}
input,select{width:100%;background:#000;border:1px solid #333;border-radius:8px;padding:10px;min-height:44px}
input:focus,select:focus{outline:none;border-color:var(--ok)}
input.changed,select.changed{border-color:var(--warn)}
input.bad{border-color:var(--crit)}
.check{display:flex;align-items:center;gap:10px;margin:14px 0 4px}
.check input{width:24px;height:24px;min-height:0;margin:0;accent-color:var(--ok)}
.check.changed{color:var(--warn)}
.range{display:flex;align-items:center;gap:12px}
.range input{padding:0;border:0;accent-color:var(--ok)}
.range span{min-width:4ch;text-align:right}
.color{display:flex;gap:10px}
.color input{flex:1;padding:4px 6px;cursor:pointer}
.err{color:var(--crit);font-size:13px;margin-top:4px}
.two{display:grid;grid-template-columns:1fr 1fr;gap:0 10px}
details>summary{cursor:pointer;color:var(--muted);margin-top:4px}
button{background:#1a1a1a;border:1px solid #333;border-radius:8px;padding:10px 14px;cursor:pointer;min-height:44px}
button:disabled{opacity:.3;cursor:default}
.node{display:grid;grid-template-columns:12px 1fr auto;gap:10px;align-items:center;border-top:1px solid var(--line);padding:10px 0}
.node:first-of-type{border-top:0}
.node input{min-height:40px;padding:8px}
.node .inst{color:var(--muted);font-size:12px;margin-top:4px;word-break:break-all}
.node .inst b{color:var(--ok);font-weight:normal}
.node .inst input{margin-top:6px}
.dot{width:10px;height:10px;border-radius:50%;background:#444}
.dot.up{background:var(--ok)}.dot.down{background:var(--crit)}
.btns{display:flex;gap:4px}
.btns button{min-width:40px;min-height:40px;padding:0}
.split{color:var(--muted);font-size:12px;border-top:1px dashed #333;padding-top:8px;margin-top:4px}
#bar{position:fixed;left:0;right:0;bottom:0;background:rgba(0,0,0,.94);border-top:1px solid var(--line);
 padding:12px 16px calc(12px + env(safe-area-inset-bottom))}
#bar div{max-width:640px;margin:0 auto;display:flex;gap:12px;align-items:center;justify-content:space-between}
#save,button.go{background:var(--ok);color:#000;border:0;font-weight:bold}
a{color:var(--ok)}
#ov{position:fixed;inset:0;background:rgba(0,0,0,.92);display:none;flex-direction:column;align-items:center;justify-content:center;text-align:center;padding:2em;z-index:9}
#ov.on{display:flex}
#ov i{width:3em;height:3em;margin-bottom:1.5em;border:.35em solid #333;border-top-color:var(--ok);border-radius:50%;animation:spin 1s linear infinite}
#ov.done i{display:none}
@keyframes spin{to{transform:rotate(360deg)}}
</style></head><body>
<header><h1>homelab<b>@</b>display</h1><div class="sub" id="status">loading...</div></header>
<main id="main"></main>
<div id="bar"><div><span class="sub" id="count">no changes</span><button id="save" disabled>Save and restart</button></div></div>
<div id="ov"><i></i><p id="ovtext"></p></div>
<script>
'use strict';
var KEY = new URLSearchParams(location.search).get('k') || '';
var S = null, W = {}, rows = [], closesAt = 0, busy = false;

var LAYOUT = [
  ['Machines', 'Machines show up here by themselves once Prometheus scrapes them. ' +
    'Give one a name to pin it: named machines come first, in this order. ' +
    'The rest follow, named after their hostname.', ['nodes']],
  ['Prometheus', 'Where the display reads its data.', ['prom_host', 'prom_port', 'prom_job']],
  ['Display', '', ['backlight', 'rotation', 'prompt_user', 'prompt_host']],
  ['Night', 'A calm animation at night. A button press shows the stats again.',
    ['night_mode', 'night_start', 'night_end', 'night_bl', 'night_saver', 'night_wake']],
  ['Colours', 'The accent colour, and when bars turn amber and red.', ['accent', 'warn_pct', 'crit_pct', 'temp_warn', 'temp_crit', 'temp_bar_max']],
  ['Time', '', ['tz']]
];
var LABEL = {
  prom_host: 'IP or name (without http:// and port)', prom_port: 'Port',
  prom_job: 'Job of node_exporter: node (Docker Compose), node-exporter (Kubernetes)',
  accent: 'Accent colour', backlight: 'Brightness', rotation: 'Orientation', prompt_user: 'Top strip: user', prompt_host: 'Top strip: host',
  night_mode: 'Night screen', night_start: 'From', night_end: 'Until', night_bl: 'Brightness at night',
  night_saver: 'Animation', night_wake: 'Minutes the stats stay after a button press',
  warn_pct: 'Amber from %', crit_pct: 'Red from %', temp_warn: 'Amber from °C', temp_crit: 'Red from °C',
  temp_bar_max: 'Temperature bar full at °C', tz: 'Time zone', hostname: 'Network name'
};
var PAIRS = {warn_pct: 1, crit_pct: 1, temp_warn: 1, temp_crit: 1, night_start: 1, night_end: 1, prompt_user: 1, prompt_host: 1};
var CHOICES = {
  rotation: [['1', 'USB-C on the right'], ['3', 'USB-C on the left']],
  night_saver: [['0', 'a different one each night'], ['2', 'cube grid'], ['3', 'tunnel'], ['4', 'zoom']]
};
var HOURS = [];
for (var h = 0; h < 24; h++) HOURS.push(['' + h, (h < 10 ? '0' : '') + h + ':00']);
CHOICES.night_start = CHOICES.night_end = HOURS;

function $(id) { return document.getElementById(id); }
function el(tag, attrs) {
  var e = document.createElement(tag);
  for (var k in attrs || {}) {
    if (k === 'text') e.textContent = attrs[k];
    else if (k === 'class') e.className = attrs[k];
    else if (k.slice(0, 2) === 'on') e[k] = attrs[k];
    else e.setAttribute(k, attrs[k]);
  }
  for (var i = 2; i < arguments.length; i++) if (arguments[i]) e.appendChild(arguments[i]);
  return e;
}
function sleep(ms) { return new Promise(function (r) { setTimeout(r, ms); }); }

function esc(t) { return String(t).replace(/[&<>"]/g, function (c) { return '&#' + c.charCodeAt(0) + ';'; }); }

// timeout (ms, optional): give up on a display that is busy or restarting
function api(path, body, timeout) {
  var o = {cache: 'no-store', headers: {'X-Key': KEY}};
  if (body) { o.method = 'POST'; o.headers['Content-Type'] = 'application/json'; o.body = JSON.stringify(body); }
  if (timeout && window.AbortController) {
    var ac = new AbortController();
    o.signal = ac.signal;
    setTimeout(function () { ac.abort(); }, timeout);
  }
  return fetch(path, o).then(function (r) {
    if (r.status === 403) throw 'closed';
    return r.json().then(function (j) { if (!r.ok && !j.errors) throw 'error'; return j; });
  });
}

function overlay(html, done) {
  $('ov').className = html ? (done ? 'on done' : 'on') : '';
  $('ovtext').innerHTML = html || '';
}

function closed() {
  S = null; closesAt = 0;
  $('bar').style.display = 'none';
  $('status').textContent = 'closed';
  var m = $('main'); m.innerHTML = '';
  m.appendChild(el('section', {}, el('h2', {text: 'The settings page is closed'}),
    el('p', {class: 'note', text: 'It only opens from the display, for 15 minutes at a time.'}),
    el('p', {text: 'On the display: hold the upper button for 5 seconds, pick Settings, and scan the new code.'})));
}

// ---- one input per setting ---------------------------------------------------
function widget(f) {
  var w = {f: f, orig: f.v}, input, box;
  var label = LABEL[f.k] || f.k;
  var help = LABEL[f.k] ? '' : f.h;
  if (f.t === 'bool') {
    input = el('input', {type: 'checkbox'});
    input.checked = f.v === 'on';
    box = el('label', {class: 'check'}, input, document.createTextNode(label));
    w.get = function () { return input.checked ? 'on' : 'off'; };
    w.mark = function (c) { box.className = c ? 'check changed' : 'check'; };
  } else {
    if (CHOICES[f.k] || f.k === 'tz') {
      input = el('select');
      var list = CHOICES[f.k] || S.tz.map(function (t) { return [t[1], t[0]]; });
      var found = false;
      list.forEach(function (c) { if (c[0] === f.v) found = true; input.appendChild(el('option', {value: c[0], text: c[1]})); });
      if (!found) input.insertBefore(el('option', {value: f.v, text: 'current: ' + f.v}), input.firstChild);
      input.value = f.v;
    } else if (f.k === 'backlight' || f.k === 'night_bl') {
      input = el('input', {type: 'range', min: f.lo, max: f.hi, value: f.v});
      var pct = el('span');
      var show = function () { pct.textContent = Math.round(input.value * 100 / 255) + '%'; };
      input.addEventListener('input', show); show();
      box = el('div', {class: 'range'}, input, pct);
    } else if (f.k === 'accent') {
      // the page takes on the colour while picking; the display after Save
      input = el('input', {type: 'color', value: f.v});
      var def = S.accent0 && el('button', {text: 'Default', onclick: function () { input.value = S.accent0; update(); }});
      box = el('div', {}, el('div', {class: 'color'}, input, def),
        el('div', {class: 'help', text: 'Prompts, healthy bars and machines that are up.'}));
    } else if (f.t === 'num') {
      input = el('input', {type: 'number', inputmode: 'numeric', min: f.lo, max: f.hi, value: f.v});
    } else if (f.t === 'secret') {
      input = el('input', {type: 'password', autocomplete: 'new-password',
        placeholder: f.set ? 'set - leave empty to keep it' : 'not set'});
    } else {
      input = el('input', {type: 'text', value: f.v, autocapitalize: 'off', autocorrect: 'off', spellcheck: 'false'});
      if (f.hi) input.maxLength = f.hi;
    }
    box = el('div', {}, el('label', {text: label}), box || input, help ? el('div', {class: 'help', text: help}) : null);
    w.get = function () { return input.value.trim(); };
    w.mark = function (c) { input.classList.toggle('changed', c); };
  }
  w.err = el('div', {class: 'err'});
  box.appendChild(w.err);
  w.changed = function () { return f.t === 'secret' ? w.get() !== '' : w.get() !== w.orig; };
  input.addEventListener('input', update);
  input.addEventListener('change', update);
  w.box = box;
  return w;
}

// ---- machines ------------------------------------------------------------------
// The node map is "instance=name,instance=name" in rack order. "192.168.1.10"
// in it also matches "192.168.1.10:9100" (as on the display).
function parseMap(s) {
  return (s || '').split(',').map(function (x) {
    var i = x.indexOf('=');
    return {i: x.slice(0, i).trim(), n: x.slice(i + 1).trim()};
  }).filter(function (e) { return e.i; });
}
function mapText(list) { return list.map(function (e) { return e.i + '=' + e.n; }).join(','); }
function matches(alias, inst) { return alias === inst || (alias.indexOf(':') < 0 && inst.indexOf(alias + ':') === 0); }
function hostOf(inst) { return inst.replace(/:\d+$/, ''); }

function buildRows() {
  var used = {};
  rows = [];
  parseMap(W.nodes.orig).forEach(function (e) {
    var n = S.nodes.filter(function (n) { return matches(e.i, n.i); })[0];
    if (n) used[n.i] = 1;
    rows.push({i: e.i, name: e.n, auto: hostOf(e.i), st: n ? n.st : 0, p: n ? n.p : false});
  });
  S.nodes.forEach(function (n) {
    if (!used[n.i]) rows.push({i: n.i, name: '', auto: n.n, st: n.st, p: n.p});
  });
}

// Named rows first, in their order; unnamed ones after, sorted like the display
function tidy() {
  var named = rows.filter(function (r) { return r.name || r.isNew; });
  var rest = rows.filter(function (r) { return !r.name && !r.isNew; });
  rest.sort(function (a, b) { return a.auto < b.auto ? -1 : a.auto > b.auto ? 1 : 0; });
  rows = named.concat(rest);
}

function rowsValue() {
  return mapText(rows.filter(function (r) { return r.name.trim() && r.i.trim(); })
    .map(function (r) { return {i: r.i.trim(), n: r.name.trim()}; }));
}

function move(idx, dir) {
  var j = idx + dir;
  if (j < 0 || j >= rows.length) return;
  var a = rows[idx]; rows[idx] = rows[j]; rows[j] = a;
  // moving pins: everything down to here keeps its place from now on
  for (var k = 0; k <= Math.max(idx, j); k++) if (!rows[k].name && !rows[k].isNew) rows[k].name = rows[k].auto;
  drawRows(); update();
}

function drawRows() {
  var box = W.nodes.list;
  box.innerHTML = '';
  var shownSplit = false;
  rows.forEach(function (r, idx) {
    if (!r.name && !r.isNew && !shownSplit && idx > 0) {
      box.appendChild(el('div', {class: 'split', text: 'not pinned: sorted by name'}));
    }
    if (!r.name && !r.isNew) shownSplit = true;
    var name = el('input', {type: 'text', value: r.name, placeholder: r.auto || 'name', maxlength: 23,
      autocapitalize: 'off', autocorrect: 'off', spellcheck: 'false'});
    name.oninput = function () { r.name = name.value; update(); };
    name.onchange = function () { r.name = name.value.trim(); tidy(); drawRows(); update(); };
    var info = el('div', {class: 'inst'});
    if (r.isNew) {
      var inst = el('input', {type: 'text', value: r.i, placeholder: 'address, e.g. 192.168.1.30:9100', maxlength: 63,
        autocapitalize: 'off', autocorrect: 'off', spellcheck: 'false', inputmode: 'url'});
      inst.oninput = function () { r.i = inst.value; update(); };
      info.appendChild(inst);
    } else {
      info.textContent = r.i;
      if (r.name) info.appendChild(el('b', {text: ' pinned'}));
    }
    r.nameInput = name;
    var up = el('button', {text: '↑', title: 'up', onclick: function () { move(idx, -1); }});
    var down = el('button', {text: '↓', title: 'down', onclick: function () { move(idx, 1); }});
    up.disabled = idx === 0;
    down.disabled = idx === rows.length - 1;
    // x: a new row goes away; a known machine loses its pin and name. One that
    // Prometheus scrapes stays in the list (with its hostname); one added by
    // address is gone after the restart.
    var rm = el('button', {text: '✕', title: r.isNew ? 'remove' : 'unpin', onclick: function () {
      if (r.isNew) rows.splice(idx, 1); else r.name = '';
      tidy(); drawRows(); update();
    }});
    rm.disabled = !r.isNew && !r.name;
    box.appendChild(el('div', {class: 'node'},
      el('span', {class: 'dot' + (r.st === 1 ? ' up' : r.st === 2 ? ' down' : '')}),
      el('div', {}, name, info),
      el('div', {class: 'btns'}, up, down, rm)));
  });
  if (!rows.length) box.appendChild(el('p', {class: 'note', text: 'No machines yet. Check the Prometheus settings below.'}));
}

function nodesWidget(f) {
  var w = {f: f, orig: mapText(parseMap(f.v))};
  w.list = el('div');
  w.err = el('div', {class: 'err'});
  var add = el('button', {text: '+ add a machine by address', onclick: function () {
    var named = rows.filter(function (r) { return r.name || r.isNew; }).length;
    rows.splice(named, 0, {i: '', name: '', auto: '', st: 0, p: false, isNew: true});
    drawRows(); update();
  }});
  w.box = el('div', {}, w.list, w.err, el('p', {}, add),
    el('div', {class: 'help', text: 'Add by address only for a machine Prometheus does not scrape: the display then checks ' +
      'it directly (up or down, no stats).'}));
  w.get = rowsValue;
  w.changed = function () { return rowsValue() !== w.orig; };
  w.mark = function () {};
  return w;
}

function checkRows() {
  var bad = '';
  rows.forEach(function (r) {
    var n = r.name.trim(), i = r.i.trim();
    if (r.isNew && i && !n) bad = 'Give ' + i + ' a name.';
    if (r.isNew && !i && n) bad = 'Add the address of ' + n + '.';
    if (/[,=]/.test(n) || /[,=\s]/.test(i)) bad = 'Names and addresses cannot contain "," or "=".';
  });
  return bad;
}

// ---- page ----------------------------------------------------------------------
function build() {
  var m = $('main'); m.innerHTML = ''; W = {};
  var byKey = {}, placed = {};
  S.fields.forEach(function (f) { byKey[f.k] = f; });
  function section(title, note, keys, into) {
    var s = el('section', {}, el('h2', {text: title}), note ? el('p', {class: 'note', text: note}) : null);
    var pair = null;
    keys.forEach(function (k) {
      var f = byKey[k];
      if (!f) return;
      placed[k] = 1;
      var w = W[k] = k === 'nodes' ? nodesWidget(f) : widget(f);
      if (PAIRS[k]) {
        if (!pair) { pair = el('div', {class: 'two'}); s.appendChild(pair); pair.appendChild(w.box); }
        else { pair.appendChild(w.box); pair = null; }
      } else { pair = null; s.appendChild(w.box); }
    });
    (into || m).appendChild(s);
    return s;
  }
  LAYOUT.forEach(function (l) { section(l[0], l[1], l[2]); });
  var rest = S.fields.map(function (f) { return f.k; }).filter(function (k) { return !placed[k]; });
  if (rest.length) {
    var d = el('details', {}, el('summary', {text: 'Advanced settings'}));
    m.appendChild(d);
    section('Advanced', 'Usually right as they are.', rest, d);
  }
  m.appendChild(firmwareSection());
  m.appendChild(el('p', {class: 'sub', text: 'Wi-Fi is changed with the hotspot: on the display, hold the upper button ' +
    'for 5 seconds and pick Hotspot.'}));
  if (W.nodes) { buildRows(); tidy(); drawRows(); }
  $('bar').style.display = '';
  update();
}

// ---- firmware updates ----------------------------------------------------------
// The display asks GitHub for the latest official release and installs it
// itself; this page only says "check" and "install".
function firmwareSection() {
  var out = el('div');
  var s = el('section', {id: 'fw'}, el('h2', {text: 'Firmware'}), el('p', {class: 'note', text: 'This is version ' + S.fw + '.'}), out);
  if (S.sys) {                                   // health; numbers that fall over days mean a leak
    var kb = function (b) { return (b / 1024).toFixed(b < 10240 ? 1 : 0) + ' KB'; };
    var up = S.sys.up, d = Math.floor(up / 86400), h = Math.floor(up % 86400 / 3600);
    s.insertBefore(el('p', {class: 'note', text: 'Running for ' + (d ? d + ' d ' : '') + h + ' h. Memory: ' + kb(S.sys.free) +
      ' free, largest block ' + kb(S.sys.block) + ', lowest ' + kb(S.sys.low) + '. Largest Prometheus answer: ' +
      kb(S.sys.prom) + '.'}), out);
  }
  if (!S.update) return s;                       // updates are off in this build
  if (S.update.back) out.appendChild(el('p', {class: 'err', text: S.update.back + ' was installed but did not show ' +
    'it works (Wi-Fi, Prometheus, check for updates), so the display went back to ' + S.fw + '.'}));
  if (S.update.err) out.appendChild(el('p', {class: 'err', text: 'The last update stopped: ' + S.update.err + '.'}));
  var check = el('button', {text: 'Check for updates'});
  s.appendChild(el('p', {}, check));
  check.onclick = function () {
    check.disabled = true; check.textContent = 'Asking GitHub...';
    api('/api/update', null, 20000).then(function (j) {
      out.innerHTML = '';
      check.textContent = 'Check again';
      if (!j.ok) { out.appendChild(el('p', {class: 'err', text: j.error + '.'})); return; }
      if (!j.newer) {
        out.appendChild(el('p', {text: j.latest === j.current ? 'Up to date: ' + j.latest + ' is the latest release.' :
          'This version is newer than the latest release (' + j.latest + ').'}));
        return;
      }
      var notes = /^https:\/\//.test(j.notes || '') ?
        el('a', {href: j.notes, target: '_blank', rel: 'noopener', text: 'What is new'}) : null;
      out.appendChild(el('p', {}, document.createTextNode(j.latest + ' is available. '), notes));
      out.appendChild(el('p', {}, el('button', {class: 'go', text: 'Install ' + j.latest,
        onclick: function () { install(j.latest); }})));
      out.appendChild(el('p', {class: 'help', text: 'Settings are kept. The display downloads it from GitHub ' +
        'and restarts, about a minute. If the new version does not start properly, it goes back to this one.'}));
      check.style.display = 'none';
    }).catch(function (e) {
      if (e === 'closed') return closed();
      out.innerHTML = '';
      out.appendChild(el('p', {class: 'err', text: 'The display did not answer.'}));
      check.textContent = 'Try again';
    }).then(function () { check.disabled = false; });
  };
  return s;
}

function install(ver) {
  for (var k in W) if (W[k].changed()) {
    if (!confirm('Your unsaved changes will be lost. Update anyway?')) return;
    break;
  }
  busy = true; update();
  var from = S.fw;
  overlay('Installing ' + esc(ver) + '...<br>The display shows the download and restarts by itself. ' +
    'Keep it powered.');
  api('/api/update', {}).then(function (j) {
    if (!j.ok) { overlay(''); alert(j.error); return; }
    for (var k in W) W[k].changed = function () { return false; };   // nothing to warn about any more
    return waitUpdated(ver, from);
  }).catch(function (e) {
    overlay('');
    if (e === 'closed') closed(); else alert('The display did not answer. Is it still on the network?');
  }).then(function () { busy = false; update(); });
}

// The display is busy downloading, then restarts: ask until it answers again
// Then the new version is on trial: it is kept once it has shown it works
// (Wi-Fi, Prometheus, an update check), or the display goes back to the old
// one and says so.
function waitUpdated(ver, from) {
  var tries = 0;
  function attempt() {
    return api('/api/state', null, 4000).then(function (s) {
      var u = s.update || {};
      if (s.fw === from && !u.err && !u.back) return again();   // answered before the download began
      if (s.fw === ver && u.trial) {
        overlay('Installed ' + esc(ver) + '.<br>Making sure it runs well, up to a minute...');
        return again();
      }
      S = s; closesAt = Date.now() + s.left * 1000; build(); tick();
      if (s.fw === ver) {
        overlay('Updated to ' + esc(ver) + ' ✓', true);
        setTimeout(function () { overlay(''); }, 2500);
      } else {
        overlay('');                               // the Firmware section says what went wrong
        $('fw').scrollIntoView({block: 'center'});
      }
    }, function (e) {
      if (e === 'closed') { overlay(''); closed(); return; }
      return again();                              // busy downloading, or restarting
    });
  }
  function again() { return ++tries > 150 ? slow() : sleep(3000).then(attempt); }
  function slow() { overlay('The display has not come back yet. Check it, then reload this page.', true); }
  return sleep(5000).then(attempt);
}

function update() {
  var n = 0;
  for (var k in W) { var c = W[k].changed(); W[k].mark(c); if (c) n++; }
  $('count').textContent = n ? n + (n > 1 ? ' changes' : ' change') : 'no changes';
  $('save').disabled = !n || busy;
  if (W.accent) document.documentElement.style.setProperty('--ok', W.accent.get());
}

function tick() {
  if (!closesAt) return;
  var left = Math.max(0, Math.round((closesAt - Date.now()) / 1000));
  var st = $('status');
  st.textContent = 'open on the display for ' + Math.floor(left / 60) + ':' + ('0' + left % 60).slice(-2) +
    (left < 120 ? ' - save soon' : '');
  st.className = left < 120 ? 'sub warn' : 'sub';
  if (!left) closed();
}

function load() {
  return api('/api/state').then(function (s) {
    S = s; closesAt = Date.now() + s.left * 1000;
    build(); tick();
  });
}

function save() {
  var set = {}, any = false;
  for (var k in W) { W[k].err.textContent = ''; if (W[k].changed()) { set[k] = W[k].get(); any = true; } }
  if (!any) return;
  if (W.nodes) { var bad = checkRows(); if (bad) { W.nodes.err.textContent = bad; W.nodes.box.scrollIntoView(); return; } }
  busy = true; update();
  overlay('Saving...');
  api('/api/save', {set: set}).then(function (j) {
    if (!j.ok) {
      overlay('');
      var first = null;
      for (var k in j.errors) {
        if (W[k]) { W[k].err.textContent = j.errors[k]; first = first || W[k].box; }
      }
      if (first) first.scrollIntoView({block: 'center'});
      return;
    }
    if (!j.restart) { overlay(''); return load(); }
    overlay('Saved. The display restarts to use the new settings.<br>This takes about 20 seconds.');
    return waitBack();
  }).catch(function (e) {
    overlay('');
    if (e === 'closed') closed(); else alert('The display did not answer. Is it still on the network?');
  }).then(function () { busy = false; update(); });
}

// After Save the display restarts: ask until it answers again
function waitBack() {
  var tries = 0;
  function attempt() {
    return api('/api/state').then(function (s) {
      S = s; closesAt = Date.now() + s.left * 1000; build(); tick();
      overlay('Saved ✓', true);
      setTimeout(function () { overlay(''); }, 1500);
    }, function (e) {
      if (e === 'closed') { overlay(''); closed(); return; }
      if (++tries > 45) { overlay('The display has not come back yet. Check it, then reload this page.', true); return; }
      return sleep(2000).then(attempt);
    });
  }
  return sleep(5000).then(attempt);
}

$('save').onclick = save;
window.addEventListener('beforeunload', function (e) {
  for (var k in W) if (W[k].changed()) { e.preventDefault(); e.returnValue = ''; return; }
});
setInterval(tick, 1000);
if (!KEY) closed();
else load().catch(function (e) {
  if (e === 'closed') closed();
  else $('status').textContent = 'The display did not answer. Reload to try again.';
});
</script>
</body></html>
)HTML";
