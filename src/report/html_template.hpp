#pragma once

namespace memscope {

// Report page; the JSON data replaces @@DATA@@.
// Split in two because MSVC limits the length of one literal.
inline constexpr const char* const kHtmlTemplate = R"HTML(<!DOCTYPE html>
<html lang="@@LANG@@">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>memscope</title>
<style>
:root { color-scheme: light; --page:#f6f6f5; --surface:#fff; --ink:#191919; --muted:#666; --line:#e2e2e0;
  --series:#257de0; --critical:#dc3c3d; --critical-ink:#b42a2b; }
@media (prefers-color-scheme: dark) { :root { color-scheme: dark; --page:#111; --surface:#191919; --ink:#efefef;
  --muted:#9c9c9c; --line:#333; --series:#338ced; --critical:#dc3c3d; --critical-ink:#f08a8a; } }
* { box-sizing: border-box; }
body { margin:0; background:var(--page); color:var(--ink); font:14px/1.45 system-ui, "Segoe UI", sans-serif; }
main { max-width:1120px; margin:0 auto; padding:24px 16px 48px; }
h1 { font-size:20px; margin:0 0 16px; overflow-wrap:anywhere; }
h2 { font-size:15px; margin:0; }
section { background:var(--surface); border:1px solid var(--line); border-radius:8px; padding:16px; margin-top:16px; }
.head { display:flex; flex-wrap:wrap; gap:8px 12px; align-items:center; justify-content:space-between; margin-bottom:12px; }
.tiles { display:grid; grid-template-columns:repeat(auto-fit,minmax(150px,1fr)); gap:12px; }
.tile { background:var(--surface); border:1px solid var(--line); border-radius:8px; padding:12px 16px; }
.tile span { color:var(--muted); } .tile strong { display:block; font-size:22px; font-weight:600; }
.bad strong { color:var(--critical-ink); }
svg { display:block; width:100%; height:240px; touch-action:pan-y; }
svg text { fill:var(--muted); font-size:12px; }
#tip { position:fixed; pointer-events:none; background:var(--ink); color:var(--surface); padding:6px 10px;
  border-radius:6px; font-size:12px; max-width:min(480px,90vw); overflow-wrap:anywhere; z-index:9; }
#flame { position:relative; overflow:hidden; }
#flame button { position:absolute; height:20px; border:0; border-radius:3px; padding:0 5px; text-align:left; cursor:pointer;
  font:12px/20px ui-monospace, Consolas, monospace; white-space:nowrap; overflow:hidden; text-overflow:ellipsis; }
#flame button:focus-visible, select:focus-visible, .plain:focus-visible { outline:2px solid var(--ink); outline-offset:1px; }
select, .plain { font:inherit; color:inherit; background:var(--surface); border:1px solid var(--line); border-radius:6px; padding:4px 10px; }
.scroll { overflow-x:auto; max-height:440px; }
table { border-collapse:collapse; width:100%; }
th, td { text-align:left; padding:6px 10px; border-bottom:1px solid var(--line); vertical-align:top; }
th { color:var(--muted); font-weight:500; position:sticky; top:0; background:var(--surface); }
td { overflow-wrap:anywhere; } .kinds td:first-child { white-space:nowrap; } td.n, th.n { text-align:right; font-variant-numeric:tabular-nums; white-space:nowrap; }
summary { cursor:pointer; color:var(--muted); margin-top:8px; }
.muted { color:var(--muted); }
</style>
</head>
<body>
<main id="app"></main>
<div id="tip" hidden></div>
<script type="application/json" id="data">@@DATA@@</script>
)HTML" R"HTML(<script>
'use strict';
const D = JSON.parse(document.getElementById('data').textContent), L = D.labels;
const app = document.getElementById('app'), tip = document.getElementById('tip');
function el(tag, props, ...children) {
  const node = Object.assign(document.createElement(tag), props || {});
  node.append(...children);
  return node;
}
function svg(tag, attributes) {
  const node = document.createElementNS('http://www.w3.org/2000/svg', tag);
  for (const key in attributes) node.setAttribute(key, attributes[key]);
  return node;
}
function bytes(n) {
  const units = ['B', 'KB', 'MB', 'GB', 'TB'];
  let i = 0;
  while (n >= 1024 && i < 4) { n /= 1024; i++; }
  return n.toFixed(i ? 1 : 0) + ' ' + units[i];
}
function showTip(text, x, y) {
  tip.textContent = text;
  tip.hidden = false;
  tip.style.left = Math.max(4, Math.min(x + 12, innerWidth - tip.offsetWidth - 8)) + 'px';
  tip.style.top = Math.max(4, y - tip.offsetHeight - 10) + 'px';
}
const hideTip = () => { tip.hidden = true; };

document.title = 'memscope: ' + D.title;
app.append(el('h1', { textContent: D.title }));
const tiles = el('div', { className: 'tiles' });
function tile(label, value, bad) {
  tiles.append(el('div', { className: 'tile' + (bad ? ' bad' : '') }, el('span', { textContent: label }),
    el('strong', { textContent: (bad ? '\u2718 ' : '') + value })));
}
tile(L.peak, bytes(D.peak) + (D.limit ? ' / ' + bytes(D.limit) : ''), D.limitExceeded);
if (D.sites.length) {
  tile(L.heapPeak, bytes(D.heapPeak));
  if (D.exactLeaks) tile(L.leaked, bytes(D.lostBytes), D.lostBytes > 0);
  tile(L.allocations, D.allocations.toLocaleString());
}
if (D.errors.length) tile(L.errors, D.errors.length, true);
app.append(tiles);

function timeline() {
  const S = D.samples;
  const last = S[S.length - 1][0], first = S[0][0], span = Math.max(last - first, 1e-6);
  let top = Math.max(...S.map(s => s[1]));
  const showLimit = D.limit > 0 && D.limit < top * 4;
  if (showLimit) top = Math.max(top, D.limit);
  let step = 1024;
  while (step * 4 < top) step *= 2;
  top = Math.ceil(top / step) * step;
  const chart = svg('svg', { role: 'img', 'aria-label': L.timeline });
  const card = el('section', {}, el('div', { className: 'head' }, el('h2', { textContent: L.timeline })), chart);
  app.append(card);
  function draw() {
    const W = chart.clientWidth || 900, H = 240, left = 72, right = W - 12, bottom = H - 26, up = 14;
    const X = t => left + (t - first) / span * (right - left), Y = v => bottom - v / top * (bottom - up);
    chart.setAttribute('viewBox', `0 0 ${W} ${H}`);
    chart.replaceChildren();
    for (let v = 0; v <= top; v += step) {
      chart.append(svg('line', { x1: left, x2: right, y1: Y(v), y2: Y(v), stroke: 'var(--line)' }));
      const label = svg('text', { x: left - 8, y: Y(v) + 4, 'text-anchor': 'end' });
      label.textContent = bytes(v);
      chart.append(label);
    }
    for (let i = 0; i <= 4; i++) {
      const at = first + span * i / 4;
      const label = svg('text', { x: X(at), y: H - 6, 'text-anchor': i === 4 ? 'end' : i ? 'middle' : 'start' });
      label.textContent = at.toFixed(span < 1 ? 2 : span < 10 ? 1 : 0) + ' s';
      chart.append(label);
    }
    if (showLimit) {
      chart.append(svg('line', { x1: left, x2: right, y1: Y(D.limit), y2: Y(D.limit), stroke: 'var(--critical)',
        'stroke-width': 1.5, 'stroke-dasharray': '6 4' }));
      const label = svg('text', { x: left + 6, y: Y(D.limit) - 5 });
      label.textContent = L.limit + ' ' + bytes(D.limit);
      chart.append(label);
    }
    chart.append(svg('path', { d: S.map((s, i) => (i ? 'L' : 'M') + X(s[0]).toFixed(1) + ' ' + Y(s[1]).toFixed(1)).join(''),
      fill: 'none', stroke: 'var(--series)', 'stroke-width': 2, 'stroke-linejoin': 'round' }));
    const hair = svg('line', { y1: up, y2: bottom, stroke: 'var(--muted)', visibility: 'hidden' });
    const dot = svg('circle', { r: 5, fill: 'var(--series)', stroke: 'var(--surface)', 'stroke-width': 2, visibility: 'hidden' });
    chart.append(hair, dot);
    chart.onpointermove = event => {
      const t = first + (event.offsetX - left) / (right - left) * span;
      const s = S.reduce((a, b) => Math.abs(b[0] - t) < Math.abs(a[0] - t) ? b : a);
      hair.setAttribute('x1', X(s[0])); hair.setAttribute('x2', X(s[0]));
      dot.setAttribute('cx', X(s[0])); dot.setAttribute('cy', Y(s[1]));
      hair.setAttribute('visibility', 'visible'); dot.setAttribute('visibility', 'visible');
      showTip(s[0].toFixed(2) + ' s: ' + bytes(s[1]), event.clientX, event.clientY);
    };
    chart.onpointerleave = () => {
      hideTip(); hair.setAttribute('visibility', 'hidden'); dot.setAttribute('visibility', 'hidden');
    };
  }
  draw();
  addEventListener('resize', draw);
  const rows = S.filter((_, i) => i % Math.ceil(S.length / 200) === 0)
    .map(s => [s[0].toFixed(2), bytes(s[1])]);
  card.append(el('details', {}, el('summary', { textContent: L.table }),
    el('div', { className: 'scroll' }, table([L.time, L.memory], rows, [0, 1]))));
}

function table(head, rows, numeric) {
  const cell = (tag, text, i) => el(tag, { textContent: text, className: numeric.includes(i) ? 'n' : '' });
  return el('table', {}, el('thead', {}, el('tr', {}, ...head.map((h, i) => cell('th', h, i)))),
    el('tbody', {}, ...rows.map(r => el('tr', {}, ...r.map((c, i) => cell('td', c, i))))));
}

function flame() {
  const metrics = [['peak', L.mPeak], ['lost', L.mLost], ['live', L.mLive], ['total', L.mTotal], ['temporary', L.mTemporary]];
  const select = el('select', { ariaLabel: L.flame }, ...metrics.map(([v, text]) => el('option', { value: v, textContent: text })));
  select.value = D.lostBytes > 0 ? 'lost' : 'peak';
  const reset = el('button', { className: 'plain', textContent: L.reset, hidden: true });
  const graph = el('div', { id: 'flame' }), list = el('div', { className: 'scroll' });
  app.append(el('section', {}, el('div', { className: 'head' }, el('h2', { textContent: L.flame }),
    el('div', {}, reset, ' ', select)), el('p', { className: 'muted', textContent: L.hint }), graph));
  app.append(el('section', {}, el('div', { className: 'head' }, el('h2', { textContent: L.sites })), list));
  // One hue, light to dark: depth of color is the share of the total.
  const ramp = ['#cce3fd', '#b6d5f8', '#9dc8f7', '#84b9f3', '#6aabf1', '#2370cd', '#1b64be', '#1757ac', '#0f4a96'];
  let root, zoom;
  const show = v => select.value === 'temporary' ? v.toLocaleString() : bytes(v);
  function build() {
    root = { name: '', value: 0, children: new Map(), parent: null };
    for (const site of D.sites) {
      const value = site[select.value];
      if (!value) continue;
      let node = root;
      node.value += value;
      for (const name of site.stack) {
        if (!node.children.has(name)) node.children.set(name, { name, value: 0, children: new Map(), parent: node });
        node = node.children.get(name);
        node.value += value;
      }
    }
    zoom = root;
    draw();
    const merged = new Map();
    for (const s of D.sites) {
      if (!s[select.value]) continue;
      const key = s.function + '\n' + s.location, row = merged.get(key) || { s, value: 0, blocks: 0 };
      row.value += s[select.value]; row.blocks += s.blocks;
      merged.set(key, row);
    }
    const rows = [...merged.values()].sort((a, b) => b.value - a.value).slice(0, 100)
      .map(r => [show(r.value), r.blocks.toLocaleString(), r.s.function, r.s.location]);
    list.replaceChildren(rows.length ? table([select.selectedOptions[0].textContent, L.blocks, L.function, L.location], rows, [0, 1])
      : el('p', { className: 'muted', textContent: L.empty }));
  }
  function draw() {
    graph.replaceChildren();
    reset.hidden = zoom === root;
    if (!root.value) { graph.style.height = 'auto'; graph.append(el('p', { className: 'muted', textContent: L.empty })); return; }
    const width = graph.clientWidth;
    let depth = 0;
    function place(node, x, w, level) {
      if (w < 2) return;
      depth = Math.max(depth, level + 1);
      const share = node.value / root.value, color = Math.min(8, Math.floor(share * 9));
      const button = el('button', { textContent: node.name });
      Object.assign(button.style, { left: x + 'px', width: Math.max(w - 2, 1) + 'px', top: level * 22 + 'px',
        background: ramp[color], color: color > 4 ? '#fff' : '#191919', padding: w < 14 ? 0 : '' });
      const text = node.name + '\n' + show(node.value) + ' (' + (share * 100).toFixed(1) + '%)';
      button.ariaLabel = text;
      button.onpointermove = e => showTip(text, e.clientX, e.clientY);
      button.onpointerleave = button.onblur = hideTip;
      button.onfocus = () => { const r = button.getBoundingClientRect(); showTip(text, r.left, r.top); };
      button.onclick = () => { hideTip(); zoom = node; draw(); };
      graph.append(button);
      let at = x;
      for (const child of [...node.children.values()].sort((a, b) => b.value - a.value)) {
        const cw = w * child.value / node.value;
        place(child, at, cw, level + 1);
        at += cw;
      }
    }
    let at = 0;
    for (const node of zoom === root ? root.children.values() : [zoom]) {
      const w = width * node.value / zoom.value;
      place(node, at, w, 0);
      at += w;
    }
    graph.style.height = depth * 22 + 'px';
  }
  select.onchange = build;
  reset.onclick = () => { zoom = root; draw(); };
  addEventListener('resize', draw);
  build();
}

if (D.samples.length > 1) timeline();
if (D.errors.length) app.append(el('section', {}, el('div', { className: 'head' }, el('h2', { textContent: L.errors })),
  el('div', { className: 'scroll kinds' }, table(['', L.allocated, L.released],
    D.errors.map(e => ['\u2718 ' + e.kind, e.allocated, e.released]), []))));
if (D.sites.length) flame();
</script>
</body>
</html>
)HTML";

}  // namespace memscope
