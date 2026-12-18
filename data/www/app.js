// MatrixBox web app — talks to the firmware REST API. SPDX-License-Identifier: MIT
'use strict';
const $ = (s, el = document) => el.querySelector(s);
const $$ = (s, el = document) => [...el.querySelectorAll(s)];
const esc = s => String(s ?? '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const view = $('#view');

const S = { tab: 'home', cfg: null, doc: null, st: null, dirty: false, timers: [] };

async function api(path, opt = {}) {
  const o = { method: opt.method || 'GET', headers: {} };
  if (opt.body !== undefined) { o.body = typeof opt.body === 'string' ? opt.body : JSON.stringify(opt.body); o.headers['Content-Type'] = 'application/json'; }
  const r = await fetch(path, o);
  const t = await r.text();
  let j; try { j = JSON.parse(t); } catch { j = { raw: t }; }
  if (!r.ok) throw new Error(j.error || ('HTTP ' + r.status));
  return j;
}
function toast(msg, ms = 2200) {
  const d = document.createElement('div'); d.className = 'toast'; d.textContent = msg;
  document.body.appendChild(d); setTimeout(() => d.remove(), ms);
}
const sleep = ms => new Promise(r => setTimeout(r, ms));
function every(fn, ms) { fn(); S.timers.push(setInterval(fn, ms)); }
function clearTimers() { S.timers.forEach(clearInterval); S.timers = []; }

// ------------------------------------------------------------------ LED preview (mirrors the device)
function ledHtml() { return '<div class="led"><canvas class="ledc"></canvas></div>'; }
async function drawFrame() {
  const cvs = $$('.ledc'); if (!cvs.length) return;
  let f; try { f = await api('/api/frame'); } catch { return; }
  const W = f.w, H = 8, P = 10;
  for (const cv of cvs) {
    cv.width = W * P; cv.height = H * P;
    const g = cv.getContext('2d');
    g.fillStyle = '#0A0606'; g.fillRect(0, 0, cv.width, cv.height);
    for (let x = 0; x < W; x++) {
      const col = parseInt(f.cols.substr(x * 2, 2), 16) || 0;
      for (let y = 0; y < H; y++) {
        g.fillStyle = (col >> y) & 1 ? '#FF3B30' : '#2A1414';
        g.beginPath(); g.arc(x * P + P / 2, y * P + P / 2, P * 0.38, 0, 7); g.fill();
      }
    }
  }
}

// ------------------------------------------------------------------ data
async function loadAll() {
  [S.cfg, S.doc] = await Promise.all([api('/api/config'), api('/api/cards')]);
  S.doc.cards ||= []; S.doc.rules ||= [];
}
async function saveCards() {
  const r = await api('/api/cards', { method: 'PUT', body: { matrixbox: 1, base: S.doc.rev, cards: S.doc.cards, rules: S.doc.rules } });
  for (let i = 0; i < 20; i++) {
    await sleep(250);
    const st = await api('/api/state');
    if (st.applySeq >= r.seq) {
      if (st.applyError === 'conflict') {
        await loadAll(); S.dirty = false;
        throw new Error('時鐘上的卡片剛被其他地方改過，已重新載入最新內容，請再改一次');
      }
      if (st.applyError) throw new Error(st.applyError);
      S.doc.rev = st.cardsRev; S.dirty = false; toast('已儲存'); return;
    }
  }
  toast('已送出（尚未確認）');
}
async function saveConfig(patch) {
  await api('/api/config', { method: 'PUT', body: patch });
  await sleep(300);
  S.cfg = await api('/api/config');
  toast('已儲存');
}
const control = (action, extra = {}) => api('/api/control', { method: 'POST', body: { action, ...extra } });

// ------------------------------------------------------------------ navigation
function setHeader(title, back) {
  $('#title').textContent = title;
  const b = $('#back'); b.hidden = !back; b.onclick = back || null;
  $('#hdr').innerHTML = '';
  $$('.fab').forEach(e => e.remove());
}
function go(tab) {
  S.tab = tab; clearTimers();
  $$('nav button').forEach(b => b.classList.toggle('on', b.dataset.tab === tab));
  window.scrollTo(0, 0);
  return ({ home: renderHome, cards: renderCards, hw: renderHw, sys: renderSys })[tab]();
}
// device glyph code points -> readable characters for the web UI
const GLY = { '\u0090': '♥', '\u0091': '₿', '\u0092': '°', '\u0095': '🔔', '\u0096': '↑', '\u0097': '↓', '\u0098': '💧', '\u0099': '°', '\u009a': 'C' };
const SMALL = '0123456789-.,: %';
const pretty = s => String(s ?? '')
  .replace(/[\u0080-\u008f]/g, c => SMALL[c.charCodeAt(0) - 0x80] || '')
  .replace(/[\u0090-\u009f]/g, c => c === '\u0093' ? ':' : (GLY[c] || ''))
  .replace(/[\u00a0-\u00a9]/g, c => String(c.charCodeAt(0) - 0xa0));
$$('nav button').forEach(b => b.onclick = () => go(b.dataset.tab));

// ------------------------------------------------------------------ home
function renderHome() {
  setHeader(S.cfg?.name || 'MatrixBox');
  view.innerHTML = `
  <div class="card"><div class="lbl" id="curName">現在顯示</div>${ledHtml()}
    <div class="g2" style="margin-top:10px"><button class="btn" id="prev">◀ 上一張</button><button class="btn" id="next">下一張 ▶</button></div></div>
  <div class="card"><div class="lbl">亮度 <b id="bv">${S.cfg.brightness}</b> / 15${S.cfg.night.on ? `　·　${esc(S.cfg.night.from)}–${esc(S.cfg.night.to)} 自動調暗` : ''}</div>
    <input type="range" id="bri" min="0" max="15" value="${S.cfg.brightness}"></div>
  <div class="card"><div class="lbl">插播一則訊息</div>
    <input id="msg" placeholder="輸入文字，例如：晚餐好了" maxlength="150">
    <div class="g2" style="margin-top:10px"><label class="row"><input type="checkbox" id="urgent">緊急（閃爍、立即打斷）</label><button class="btn primary" id="send">送出</button></div></div>
  <div class="card" id="status"></div>`;
  $('#prev').onclick = () => control('prev');
  $('#next').onclick = () => control('next');
  $('#bri').oninput = e => $('#bv').textContent = e.target.value;
  $('#bri').onchange = e => { S.cfg.brightness = +e.target.value; control('brightness', { value: +e.target.value }); };
  $('#send').onclick = async () => {
    const text = $('#msg').value.trim(); if (!text) return;
    const u = $('#urgent').checked;
    await api('/api/message', { method: 'POST', body: { text, priority: u ? 'high' : 'normal', effect: u ? 'blink' : '', repeat: u ? 3 : 1 } });
    $('#msg').value = ''; toast('已送出');
  };
  every(drawFrame, 400);
  every(async () => {
    try { S.st = await api('/api/state'); } catch { return; }
    const s = S.st;
    $('#curName').textContent = `現在顯示 · ${s.current.name}` + (s.current.index >= 0 ? `（${s.current.index + 1} / ${s.total}）` : '');
    $('#status').innerHTML = `
      <div class="kv"><span><i class="dot ${s.ip ? 'ok' : 'bad'}"></i>Wi-Fi</span><span>${esc(s.ip || '未連線')}${s.ip ? ` · ${s.rssi} dBm` : ''}</span></div>
      <div class="kv"><span><i class="dot ${!s.mqtt.configured ? '' : s.mqtt.connected ? 'ok' : 'bad'}"></i>MQTT</span><span>${!s.mqtt.configured ? '未設定' : s.mqtt.connected ? '已連線' : '連線中…'}</span></div>
      <div class="kv"><span>時間</span><span>${s.timeValid ? esc(s.time) : '尚未對時'}</span></div>
      <div class="kv"><span>記憶體</span><span>${(s.heap / 1024).toFixed(1)} KB 可用 · ${esc(s.chip)}</span></div>`;
  }, 2000);
}

// ------------------------------------------------------------------ cards list
const TYPES = [
  { t: 'clock', ic: '12:00', n: '時鐘', d: '時:分、秒、12/24 小時' },
  { t: 'date', ic: 'MM-DD', n: '日期', d: '多種格式' },
  { t: 'text', ic: 'Aa', n: '文字', d: '固定訊息' },
  { t: 'countdown', ic: '-3D', n: '倒數', d: '到某天還有多久' },
  { t: 'json', ic: '{ }', n: '任意 API', d: '網址＋欄位，顯示任何 JSON 數值', hl: 1 },
  { t: 'mqtt', ic: 'MQTT', n: 'MQTT', d: '訂閱感測器即時數值', hl: 1 },
  { t: 'weather', ic: '°C', n: '天氣', d: 'Open-Meteo，免金鑰' },
  { t: 'weather_owm', ic: '°C', n: '天氣（OpenWeather）', d: '已有金鑰 owm 時用' },
  { t: 'crypto', ic: 'BTC', n: '幣價', d: 'CoinGecko，免金鑰' },
  { t: 'rtc_temp', ic: 'RTC', n: '板上溫度', d: 'DS3231 晶片溫度' },
  { t: 'rule', ic: '⚡', n: '事件規則', d: '收到 MQTT 訊息就插播' },
  { t: 'import', ic: '⇩', n: '從範本匯入', d: '貼上別人分享的 JSON' },
];
const typeLabel = t => ({ clock: '時鐘', date: '日期', text: '文字', countdown: '倒數', json: '任意 API', mqtt: 'MQTT', rtc_temp: '板上溫度' })[t] || t;
function cardSummary(c) {
  const st = S.st?.cards?.find(x => x.id === c.id);
  const v = st ? `→ ${pretty(st.display)}` : '';
  const err = st && st.ok === false && st.err ? ` ⚠ ${st.err}` : '';
  return `${c.duration_s || 6} 秒 ${v}${err}`;
}
async function renderCards() {
  setHeader('卡片');
  $('#hdr').innerHTML = '<button class="ibtn" id="exp">匯出</button>';
  try { S.st = await api('/api/state'); } catch {}
  const cs = S.doc.cards, rs = S.doc.rules;
  view.innerHTML = `
    ${cs.map((c, i) => `<div class="item">
      <div class="mv"><button data-up="${i}">▲</button><button data-dn="${i}">▼</button></div>
      <div class="t" data-edit="${i}"><b>${esc(c.name || c.type)}</b><small>${esc(cardSummary(c))}</small></div>
      <span class="badge">${esc(c.type)}</span>
      <label class="sw"><input type="checkbox" data-en="${i}" ${c.enabled !== false ? 'checked' : ''}><span></span></label></div>`).join('')}
    <div class="lbl" style="margin-top:16px">事件規則（MQTT 收到符合的訊息就插播）</div>
    ${rs.length ? rs.map((r, i) => `<div class="item">
      <div class="t" data-redit="${i}"><b>⚡ ${esc(r.id)}</b><small>${esc(r.topic)} · ${esc(r.match?.path || '整段')} ${esc(r.match?.op)} ${esc(r.match?.value ?? '')}</small></div>
      <label class="sw"><input type="checkbox" data-ren="${i}" ${r.enabled !== false ? 'checked' : ''}><span></span></label></div>`).join('') : '<p class="hint">尚無規則</p>'}
    <p class="hint">${cs.length} 張卡片（上限依晶片：ESP8266 24 張、ESP32 64 張）。點卡片編輯，▲▼ 排序。</p>
    <button class="btn primary" id="saveAll" ${S.dirty ? '' : 'hidden'}>儲存排序／開關</button>`;
  const mark = () => { S.dirty = true; $('#saveAll').hidden = false; };
  $$('[data-up]').forEach(b => b.onclick = () => { const i = +b.dataset.up; if (i > 0) { [cs[i - 1], cs[i]] = [cs[i], cs[i - 1]]; S.dirty = true; renderCards(); } });
  $$('[data-dn]').forEach(b => b.onclick = () => { const i = +b.dataset.dn; if (i < cs.length - 1) { [cs[i + 1], cs[i]] = [cs[i], cs[i + 1]]; S.dirty = true; renderCards(); } });
  $$('[data-en]').forEach(b => b.onchange = () => { cs[+b.dataset.en].enabled = b.checked; mark(); });
  $$('[data-ren]').forEach(b => b.onchange = () => { rs[+b.dataset.ren].enabled = b.checked; mark(); });
  $$('[data-edit]').forEach(b => b.onclick = () => editCard(+b.dataset.edit));
  $$('[data-redit]').forEach(b => b.onclick = () => editRule(+b.dataset.redit));
  $('#saveAll').onclick = async () => { try { await saveCards(); renderCards(); } catch (e) { toast('錯誤：' + e.message, 4000); } };
  $('#exp').onclick = exportCards;
  const fab = document.createElement('button'); fab.className = 'fab'; fab.textContent = '＋'; fab.onclick = pickType;
  document.body.appendChild(fab);
}

function pickType() {
  setHeader('新增卡片', () => go('cards'));
  view.innerHTML = `<div class="types">${TYPES.map(x => `<div class="type ${x.hl ? 'hl' : ''}" data-t="${x.t}"><span class="ic">${esc(x.ic)}</span><b>${x.n}</b><small>${x.d}</small></div>`).join('')}</div>`;
  $$('.type').forEach(el => el.onclick = () => {
    const t = el.dataset.t;
    if (t === 'rule') return editRule(-1);
    if (t === 'import') return importCards();
    editCard(-1, newCard(t));
  });
}

function newId(p = 'c') { return p + Date.now().toString(36).slice(-6); }
function newCard(t) {
  const base = { id: newId(), type: t, name: typeLabel(t), enabled: true, duration_s: 6, effect_in: 'scroll_left', effect_out: 'scroll_left' };
  switch (t) {
    case 'clock': return { ...base, style: 'hhmm_ss', duration_s: 15, effect_in: 'print', effect_out: 'print' };
    case 'date': return { ...base, format: 'MM-DD ddd', duration_s: 4, effect_in: 'scroll_up', effect_out: 'scroll_up' };
    case 'text': return { ...base, text: 'Hello' };
    case 'countdown': return { ...base, target: '', format: '{d}D {h}H' };
    case 'json': return { ...base, url: '', paths: { value: '' }, format: '{value}', refresh_s: 600 };
    case 'mqtt': return { ...base, topic: '', paths: { value: '' }, format: '{value}', missing: '--', stale_s: 300 };
    case 'weather': return { ...base, type: 'json', name: '天氣', url: 'https://api.open-meteo.com/v1/forecast?latitude=25.03&longitude=121.56&current=temperature_2m,relative_humidity_2m', paths: { temp: 'current.temperature_2m', hum: 'current.relative_humidity_2m' }, format: '{temp:.0f}{icon:deg}C  {hum}%', font: 'small', refresh_s: 900 };
    case 'weather_owm': return { ...base, type: 'json', name: '天氣', url: 'https://api.openweathermap.org/data/2.5/weather?lat=25.03&lon=121.56&units=metric&appid={secret:owm}', paths: { temp: 'main.temp', hum: 'main.humidity' }, format: '{temp:.0f}{icon:deg}C  {hum}%', font: 'small', refresh_s: 900 };
    case 'crypto': return { ...base, type: 'json', name: 'BTC', url: 'https://api.coingecko.com/api/v3/simple/price?ids=bitcoin&vs_currencies=usd', paths: { value: 'bitcoin.usd' }, format: '{icon:btc}{value:,.0f}', refresh_s: 300, font: 'small' };
    case 'rtc_temp': return { ...base, offset: 0, format: '{value:.1f}{icon:deg}C' };
  }
  return base;
}

// ------------------------------------------------------------------ card editor
const FX = [['scroll_left', '左捲'], ['scroll_right', '右捲'], ['scroll_up', '上捲'], ['scroll_down', '下捲'], ['print', '直接顯示'], ['fade', '淡入淡出'], ['wipe', '擦入'], ['wipe_cursor', '游標擦入'], ['opening', '中間打開'], ['closing', '兩側合上'], ['slice', '切片'], ['mesh', '網格'], ['blinds', '百葉窗'], ['dissolve', '溶解'], ['grow_up', '向上長出'], ['grow_down', '向下長出'], ['scan', '掃描'], ['random', '隨機點']];
const opt = (list, v) => list.map(([k, n]) => `<option value="${k}" ${k === v ? 'selected' : ''}>${n}</option>`).join('');
const DAYS = ['日', '一', '二', '三', '四', '五', '六'];

function pathRows(paths) {
  const e = Object.entries(paths || { value: '' });
  return e.map(([k, p]) => `<div class="pathrow"><input class="mono pk" value="${esc(k)}" placeholder="名稱"><input class="mono pp" value="${esc(p)}" placeholder="欄位路徑，例：main.temp"><button class="pdel">✕</button></div>`).join('');
}
function readPaths() {
  const o = {};
  $$('.pathrow').forEach(r => { const k = $('.pk', r).value.trim(), p = $('.pp', r).value.trim(); if (k) o[k] = p; });
  return o;
}

function editCard(idx, fresh) {
  const c = fresh || structuredClone(S.doc.cards[idx]);
  const isNew = idx < 0;
  setHeader(c.name || typeLabel(c.type), () => go('cards'));
  $('#hdr').innerHTML = `<span class="badge">${esc(c.type)}</span>`;
  const t = c.type;
  const sch = c.schedule || {}, w = c.when || {};
  const days = Array.isArray(sch.days) ? sch.days : [0, 1, 2, 3, 4, 5, 6];
  const typeFields = {
    clock: `<div class="lbl">樣式</div><select id="style">${opt([['hhmm_ss', '時:分＋小字秒'], ['hhmm', '時:分（冒號閃爍）'], ['12h', '12 小時制']], c.style)}</select>`,
    date: `<div class="lbl">格式（YYYY YY MM DD ddd=星期 mmm=月份）</div><input id="format" class="mono" value="${esc(c.format)}">`,
    text: `<div class="lbl">文字</div><input id="text" value="${esc(c.text)}" maxlength="150">`,
    countdown: `<div class="lbl">目標時間</div><input id="target" type="datetime-local" value="${esc(c.target)}">
      <div class="lbl">格式（{d} 天 {h} 時 {m} 分 {s} 秒）</div><input id="format" class="mono" value="${esc(c.format)}">`,
    rtc_temp: `<div class="g2"><div><div class="lbl">溫度校正</div><input id="offset" type="number" step="0.1" value="${c.offset ?? 0}"></div>
      <div><div class="lbl">格式</div><input id="format" class="mono" value="${esc(c.format)}"></div></div>`,
    json: `<div class="lbl">網址（可用 {secret:名稱} 帶入金鑰）</div><input id="url" class="mono" value="${esc(c.url)}">
      <div class="lbl">欄位（名稱 ← JSON 路徑，最多 4 個）</div><div id="paths">${pathRows(c.paths || (c.path ? { value: c.path } : null))}</div>
      <button class="btn" id="addPath" style="padding:8px">＋ 欄位</button>
      <div class="lbl">顯示格式</div><input id="format" class="mono" value="${esc(c.format)}">
      <p class="hint">{名稱} 原樣、{名稱:.1f} 小數一位、{名稱:,} 千分位；圖示 {icon:heart|btc|deg|bell|up|down|drop}</p>
      <div class="g2"><div><div class="lbl">更新間隔（秒）</div><input id="refresh_s" type="number" min="10" value="${c.refresh_s ?? 600}"></div>
      <div><div class="lbl">沒有資料時</div><input id="missing" class="mono" value="${esc(c.missing ?? '--')}"></div></div>
      <details><summary>進階：HTTP 標頭</summary><input id="header" class="mono" placeholder="Authorization: Bearer {secret:token}" value="${esc(c.header)}"></details>
      <button class="btn" id="test" style="margin-top:12px">▶ 測試：讓時鐘實際抓一次</button><div id="testOut"></div>`,
    mqtt: `<div class="lbl">Topic（可用 + 和 # 萬用字元）</div><input id="topic" class="mono" value="${esc(c.topic)}" placeholder="home/livingroom/sensor">
      <div class="lbl">欄位（名稱 ← JSON 路徑；路徑留空 = 整段訊息）</div><div id="paths">${pathRows(c.paths || (c.path ? { value: c.path } : null))}</div>
      <button class="btn" id="addPath" style="padding:8px">＋ 欄位</button>
      <div class="lbl">顯示格式</div><input id="format" class="mono" value="${esc(c.format)}">
      <p class="hint">例：{icon:heart}{hr} {br}　圖示 heart btc deg bell up down drop</p>
      <div class="g2"><div><div class="lbl">沒有欄位時顯示</div><input id="missing" class="mono" value="${esc(c.missing ?? '--')}"></div>
      <div><div class="lbl">逾時（秒，0 = 不檢查）</div><input id="stale_s" type="number" min="0" value="${c.stale_s ?? 0}"></div></div>
      <div id="lastMsg"></div>`,
  }[t] || '';
  view.innerHTML = `
    <div class="card" style="padding:10px">${ledHtml()}
      <div class="g2" style="margin-top:8px"><button class="btn" id="pv">在時鐘上預覽</button><button class="btn primary" id="save">儲存</button></div></div>
    <div class="lbl">名稱</div><input id="name" value="${esc(c.name)}">
    ${typeFields}
    <div class="g3" style="margin-top:4px">
      <div><div class="lbl">停留（秒）</div><input id="duration_s" type="number" min="1" value="${c.duration_s ?? 6}"></div>
      <div><div class="lbl">進場</div><select id="effect_in">${opt(FX, c.effect_in)}</select></div>
      <div><div class="lbl">出場</div><select id="effect_out">${opt(FX, c.effect_out)}</select></div></div>
    <div class="g3">
      <div><div class="lbl">速度（ms/格）</div><input id="speed" type="number" min="5" max="250" value="${c.speed ?? 40}"></div>
      <div><div class="lbl">對齊</div><select id="align">${opt([['center', '置中'], ['left', '靠左'], ['right', '靠右']], c.align || 'center')}</select></div>
      <div><div class="lbl">數字字型</div><select id="font">${opt([['', '一般'], ['small', '小字']], c.font || '')}</select></div></div>
    <details ${c.schedule ? 'open' : ''}><summary>顯示時段</summary>
      <div class="days">${DAYS.map((d, i) => `<label><input type="checkbox" class="day" value="${i}" ${days.includes(i) ? 'checked' : ''}><span>${d}</span></label>`).join('')}</div>
      <div class="g2" style="margin-top:8px"><input id="from" type="time" value="${esc(sch.from || '')}"><input id="to" type="time" value="${esc(sch.to || '')}"></div>
      <p class="hint">時間留空 = 全天</p></details>
    ${['json', 'mqtt', 'rtc_temp'].includes(t) ? `<details ${c.when ? 'open' : ''}><summary>條件</summary>
      <div class="g4"><input id="wfield" class="mono" placeholder="欄位" value="${esc(w.field || '')}">
      <select id="wop">${opt([['', '（無）'], ['>', '>'], ['<', '<'], ['>=', '≥'], ['<=', '≤'], ['==', '='], ['!=', '≠'], ['outside', '不在'], ['inside', '在']], w.op || '')}</select>
      <input id="wv1" type="number" step="any" placeholder="值" value="${Array.isArray(w.value) ? w.value[0] : (w.value ?? '')}">
      <input id="wv2" type="number" step="any" placeholder="～上限" value="${Array.isArray(w.value) ? w.value[1] : ''}"></div>
      <div class="lbl">成立時</div><select id="wthen">${opt([['blink', '閃爍'], ['invert', '反白'], ['show', '才顯示這張卡']], w.then || 'blink')}</select></details>` : ''}
    ${isNew ? '' : '<button class="btn danger" id="del" style="margin-top:16px">刪除這張卡片</button>'}`;

  $('#addPath')?.addEventListener('click', () => { if ($$('.pathrow').length < 4) $('#paths').insertAdjacentHTML('beforeend', pathRows({ ['v' + ($$('.pathrow').length + 1)]: '' })); bindPathDel(); });
  const bindPathDel = () => $$('.pdel').forEach(b => b.onclick = () => b.parentElement.remove());
  bindPathDel();

  const collect = () => {
    const v = id => $('#' + id)?.value;
    const n = { ...c, name: v('name').trim() || typeLabel(t), duration_s: +v('duration_s') || 6, effect_in: v('effect_in'), effect_out: v('effect_out'), speed: +v('speed') || 40, align: v('align') };
    if (v('font')) n.font = v('font'); else delete n.font;
    for (const k of ['style', 'format', 'text', 'target', 'url', 'header', 'topic', 'missing']) if ($('#' + k)) n[k] = v(k);
    for (const k of ['offset', 'refresh_s', 'stale_s']) if ($('#' + k)) n[k] = +v(k);
    if ($('#paths')) { n.paths = readPaths(); delete n.path; }
    const dsel = $$('.day').filter(x => x.checked).map(x => +x.value);
    if (dsel.length < 7 || v('from') || v('to')) { n.schedule = { days: dsel }; if (v('from') && v('to')) { n.schedule.from = v('from'); n.schedule.to = v('to'); } }
    else delete n.schedule;
    if ($('#wop') && v('wop')) {
      const two = ['outside', 'inside'].includes(v('wop'));
      n.when = { field: v('wfield') || Object.keys(n.paths || { value: 1 })[0], op: v('wop'), value: two ? [+v('wv1'), +v('wv2')] : +v('wv1'), then: v('wthen') };
    } else delete n.when;
    return n;
  };
  const commit = async () => {
    const n = collect();
    if (isNew) S.doc.cards.push(n); else S.doc.cards[idx] = n;
    await saveCards();
    return n;
  };
  $('#save').onclick = async () => { try { await commit(); go('cards'); } catch (e) { toast('錯誤：' + e.message, 4000); } };
  $('#pv').onclick = async () => {
    try { const n = await commit(); if (isNew) idx = S.doc.cards.length - 1; await control('preview', { id: n.id }); editCard(idx); } catch (e) { toast('錯誤：' + e.message, 4000); }
  };
  $('#del')?.addEventListener('click', async () => {
    if (!confirm('刪除「' + c.name + '」？')) return;
    S.doc.cards.splice(idx, 1);
    try { await saveCards(); go('cards'); } catch (e) { toast('錯誤：' + e.message, 4000); }
  });
  $('#test')?.addEventListener('click', async () => {
    const out = $('#testOut');
    out.innerHTML = '<div class="result">測試中…（時鐘會在換卡時抓，最多約 15 秒）</div>';
    // ESP8266 drops web requests for a second or two while a TLS fetch runs: retry instead of giving up.
    for (let i = 0; ; i++) {
      try { await api('/api/test', { method: 'POST', body: collect() }); break; }
      catch { if (i >= 5) { out.innerHTML = '<div class="result err">送不出測試請求，請稍後再試</div>'; return; } await sleep(1000); }
    }
    for (let i = 0; i < 40; i++) {
      await sleep(500);
      let r; try { r = await api('/api/test'); } catch { continue; }
      if (r.busy || (r.http === undefined && !r.error)) continue;
      const vals = Object.entries(r.values || {}).map(([k, v]) => `${k} = ${v || '（找不到）'}`).join('\n');
      out.innerHTML = `<div class="result ${r.ok ? '' : 'err'}">HTTP ${r.http} · ${r.bytes || '?'} B · ${(r.ms / 1000).toFixed(1)} 秒${r.error ? '\n錯誤：' + esc(r.error) : ''}\n${esc(vals)}\n顯示：${esc(pretty(r.display))}</div>`;
      return;
    }
    out.innerHTML = '<div class="result err">逾時，沒有收到結果</div>';
  });
  every(drawFrame, 400);
  if (t === 'mqtt' && !isNew) every(async () => {
    const st = await api('/api/state').catch(() => null);
    const x = st?.cards?.find(k => k.id === c.id);
    if (x && $('#lastMsg')) $('#lastMsg').innerHTML = `<div class="lbl">最後收到</div><div class="result">${x.age < 0 ? '尚未收到' : x.age + ' 秒前'} · ${esc(JSON.stringify(x.values || {}))}\n顯示：${esc(pretty(x.display))}</div>`;
  }, 2000);
}

// ------------------------------------------------------------------ rule editor
function editRule(idx) {
  const r = idx >= 0 ? structuredClone(S.doc.rules[idx]) : { id: newId('r'), enabled: true, topic: '', match: { path: 'state', op: '==', value: 'open' }, message: { text: 'ALERT', priority: 'high', effect: 'blink', repeat: 5 } };
  setHeader('事件規則', () => go('cards'));
  view.innerHTML = `
    <div class="lbl">名稱</div><input id="rid" value="${esc(r.id)}">
    <div class="lbl">Topic</div><input id="rtopic" class="mono" value="${esc(r.topic)}" placeholder="home/+/alarm">
    <div class="lbl">條件：欄位（留空 = 整段訊息）／比較／值</div>
    <div class="g3"><input id="rpath" class="mono" value="${esc(r.match.path)}">
      <select id="rop">${opt([['==', '='], ['!=', '≠'], ['>', '>'], ['<', '<'], ['>=', '≥'], ['<=', '≤'], ['contains', '包含'], ['exists', '有這個欄位'], ['missing', '沒有這個欄位']], r.match.op)}</select>
      <input id="rval" class="mono" value="${esc(r.match.value ?? '')}"></div>
    <div class="lbl">插播文字（可用 {欄位} 帶入訊息內容、{icon:bell}）</div><input id="rtext" value="${esc(r.message.text)}">
    <div class="g3"><div><div class="lbl">優先</div><select id="rprio">${opt([['high', '立即打斷'], ['normal', '排隊']], r.message.priority)}</select></div>
      <div><div class="lbl">效果</div><select id="reff">${opt([['blink', '閃爍'], ['', '捲動']], r.message.effect || '')}</select></div>
      <div><div class="lbl">重複</div><input id="rrep" type="number" min="1" max="50" value="${r.message.repeat ?? 3}"></div></div>
    <div class="g2" style="margin-top:16px">${idx >= 0 ? '<button class="btn danger" id="rdel">刪除</button>' : '<span></span>'}<button class="btn primary" id="rsave">儲存</button></div>`;
  $('#rsave').onclick = async () => {
    const v = id => $('#' + id).value;
    const n = { id: v('rid').trim() || newId('r'), enabled: r.enabled !== false, topic: v('rtopic').trim(), match: { path: v('rpath').trim(), op: v('rop'), value: v('rval') }, message: { text: v('rtext'), priority: v('rprio'), effect: v('reff'), repeat: +v('rrep') || 1 } };
    if (idx >= 0) S.doc.rules[idx] = n; else S.doc.rules.push(n);
    try { await saveCards(); go('cards'); } catch (e) { toast('錯誤：' + e.message, 4000); }
  };
  $('#rdel')?.addEventListener('click', async () => { S.doc.rules.splice(idx, 1); try { await saveCards(); go('cards'); } catch (e) { toast(e.message); } });
}

// ------------------------------------------------------------------ export / import
function exportCards() {
  setHeader('匯出範本', () => go('cards'));
  const build = strip => {
    const d = structuredClone({ matrixbox: 1, cards: S.doc.cards, rules: S.doc.rules });
    if (strip) {
      d.cards.forEach(c => { if (c.topic) c.topic = '<your/topic>'; });
      d.rules.forEach(r => { if (r.topic) r.topic = '<your/topic>'; });
    }
    return JSON.stringify(d, null, 1);
  };
  view.innerHTML = `<p class="hint">金鑰不在卡片裡（只有 {secret:名稱}），可以放心分享。</p>
    <label class="row" style="margin:10px 0"><input type="checkbox" id="strip" checked>移除 MQTT topic（裡面常有裝置 ID）</label>
    <textarea id="out" readonly></textarea>
    <div class="g2" style="margin-top:10px"><button class="btn" id="copy">複製</button><button class="btn primary" id="dl">下載 .json</button></div>`;
  const upd = () => $('#out').value = build($('#strip').checked);
  $('#strip').onchange = upd; upd();
  $('#copy').onclick = () => { navigator.clipboard?.writeText($('#out').value); toast('已複製'); };
  $('#dl').onclick = () => { const a = document.createElement('a'); a.href = URL.createObjectURL(new Blob([$('#out').value], { type: 'application/json' })); a.download = 'matrixbox-cards.json'; a.click(); };
}
function importCards() {
  setHeader('匯入範本', () => go('cards'));
  view.innerHTML = `<div class="lbl">貼上範本 JSON</div><textarea id="in" placeholder='{"matrixbox":1,"cards":[...]}'></textarea>
    <input type="file" id="file" accept=".json" style="margin-top:8px">
    <div class="g2" style="margin-top:10px"><button class="btn" id="append">加到現有卡片後面</button><button class="btn primary" id="replace">取代全部</button></div>
    <div id="need"></div>`;
  $('#file').onchange = async e => { $('#in').value = await e.target.files[0].text(); };
  const run = async replace => {
    let d; try { d = JSON.parse($('#in').value); } catch { return toast('不是有效的 JSON'); }
    const cs = (d.cards || []).map(c => ({ ...c, id: newId() }));
    const rs = d.rules || [];
    if (replace) { S.doc.cards = cs; S.doc.rules = rs; } else { S.doc.cards.push(...cs); S.doc.rules.push(...rs); }
    const needs = new Set(); JSON.stringify(d).replace(/\{secret:([\w-]+)\}/g, (_, n) => needs.add(n));
    const topics = JSON.stringify(d).includes('<your/topic>');
    try { await saveCards(); } catch (e) { return toast('錯誤：' + e.message, 4000); }
    $('#need').innerHTML = (needs.size ? `<p class="hint warn">這份範本需要金鑰：${[...needs].join('、')}，請到「系統 › 金鑰」設定。</p>` : '') +
      (topics ? '<p class="hint warn">有 MQTT topic 需要填寫（顯示為 &lt;your/topic&gt;）。</p>' : '') + '<p class="hint">已匯入。</p>';
  };
  $('#append').onclick = () => run(false);
  $('#replace').onclick = () => confirm('取代全部卡片？') && run(true);
}

// ------------------------------------------------------------------ hardware
const PRESETS = {
  kit: { label: '參考套件（ESP-12＋4×MAX7219＋DS3231）', hw: { clk: 14, din: 13, cs: 15, devices: 4, sda: 5, scl: 4, button: 0, tilt: 16, orient: 7 } },
  d1: { label: 'D1 mini＋FC-16 模組', hw: { clk: 14, din: 13, cs: 12, devices: 4, sda: -1, scl: -1, button: 0, tilt: -1, orient: 4 } },
  esp32: { label: 'ESP32 DevKit＋FC-16 模組', hw: { clk: 18, din: 23, cs: 5, devices: 4, sda: 21, scl: 22, button: 0, tilt: -1, orient: 4 } },
  c3: { label: 'ESP32-C3（SuperMini 等）＋FC-16 模組', hw: { clk: 4, din: 6, cs: 7, devices: 4, sda: 5, scl: 10, button: 9, tilt: -1, orient: 4 } },
};
const ORIENTS = ['1', '2', '3 · Generic', '4', '5 · FC-16', '6', '7 · Parola', '8 · ICStation'];
async function renderHw() {
  setHeader('硬體');
  try { S.st = await api('/api/state'); } catch {}
  const h = S.cfg.hw;
  const num = (id, v, lbl) => `<div><div class="lbl">${lbl}</div><input id="${id}" type="number" value="${v}"></div>`;
  view.innerHTML = `
    <div class="card"><div class="lbl">預設組合（${esc(S.cfg.chip)}）</div>
      <select id="preset"><option value="">自訂</option>${Object.entries(PRESETS).map(([k, p]) => `<option value="${k}">${p.label}</option>`).join('')}</select>
      <div class="g2">${num('clk', h.clk, 'CLK')}${num('din', h.din, 'DIN')}${num('cs', h.cs, 'CS')}${num('devices', h.devices, '模組片數')}</div></div>
    <div class="card"><div class="lbl">方向測試：點一個號碼，時鐘會顯示「號碼 AB↑」，選文字正確、箭頭朝上的那個</div>
      <div class="g4 orient">${ORIENTS.map((n, i) => `<button class="btn ${i === h.orient ? 'on' : ''}" data-o="${i}">${n}</button>`).join('')}</div>
      <div class="g2" style="margin-top:10px"><button class="btn" id="ostop">結束測試</button><button class="btn primary" id="ouse" disabled>用這個方向</button></div></div>
    <div class="card"><div class="lbl">DS3231 時鐘晶片（-1 = 沒有）</div>
      <div class="g2">${num('sda', h.sda, 'SDA')}${num('scl', h.scl, 'SCL')}</div>
      <div class="lbl">按鈕 GPIO（-1 = 沒有）</div><input id="button" type="number" value="${h.button}">
      <p class="hint">短按：下一張　長按 2 秒：顯示 IP　長按 10 秒放開：清除 Wi-Fi 重新設定</p>
      <div class="lbl">水銀開關 GPIO（-1 = 沒有）</div><input id="tilt" type="number" value="${h.tilt ?? -1}">
      <label class="row"><input type="checkbox" id="tiltInvert" ${h.tiltInvert ? 'checked' : ''}>反向（翻過來時畫面反而倒了就勾這個）</label>
      <p class="hint">把時鐘上下翻轉，畫面會自動轉 180°。${S.st && S.st.tilt ? `目前：${S.st.tilt.flipped ? '已翻轉' : '正向'}（腳位 ${S.st.tilt.level ? '高' : '低'}）` : ''}</p></div>
    <button class="btn primary" id="hsave">儲存硬體設定</button>
    <p class="hint">接腳、片數變更後畫面會立即重設；DS3231、按鈕與水銀開關的變更在重新開機後生效。</p>`;
  let picked = h.orient;
  $('#preset').onchange = e => { const p = PRESETS[e.target.value]; if (!p) return; for (const [k, v] of Object.entries(p.hw)) if ($('#' + k)) $('#' + k).value = v; picked = p.hw.orient; $$('[data-o]').forEach(x => x.classList.toggle('on', +x.dataset.o === picked)); };
  $$('[data-o]').forEach(b => b.onclick = async () => {
    picked = +b.dataset.o; $$('[data-o]').forEach(x => x.classList.toggle('on', x === b));
    await control('orient', { value: picked }); $('#ouse').disabled = false;
  });
  $('#ostop').onclick = () => control('orient', { value: -1 });
  $('#ouse').onclick = async () => { await control('orient', { value: -1 }); await saveConfig({ hw: { orient: picked } }); renderHw(); };
  $('#hsave').onclick = async () => {
    const g = id => +$('#' + id).value;
    await saveConfig({ hw: { clk: g('clk'), din: g('din'), cs: g('cs'), devices: g('devices'), sda: g('sda'), scl: g('scl'), button: g('button'), tilt: g('tilt'), tiltInvert: $('#tiltInvert').checked, orient: picked } });
    renderHw();
  };
}

// ------------------------------------------------------------------ system
const TZ = [['Asia/Taipei', 'CST-8'], ['Asia/Hong_Kong', 'HKT-8'], ['Asia/Shanghai', 'CST-8'], ['Asia/Singapore', '<+08>-8'], ['Asia/Tokyo', 'JST-9'], ['Asia/Seoul', 'KST-9'], ['Asia/Bangkok', '<+07>-7'], ['Asia/Kolkata', 'IST-5:30'], ['Europe/London', 'GMT0BST,M3.5.0/1,M10.5.0'], ['Europe/Berlin', 'CET-1CEST,M3.5.0,M10.5.0/3'], ['America/New_York', 'EST5EDT,M3.2.0,M11.1.0'], ['America/Chicago', 'CST6CDT,M3.2.0,M11.1.0'], ['America/Denver', 'MST7MDT,M3.2.0,M11.1.0'], ['America/Los_Angeles', 'PST8PDT,M3.2.0,M11.1.0'], ['Australia/Sydney', 'AEST-10AEDT,M10.1.0,M4.1.0/3'], ['UTC', 'UTC0']];
async function renderSys() {
  setHeader('系統');
  const c = S.cfg, m = c.mqtt;
  let secrets = []; try { secrets = await api('/api/secrets'); } catch {}
  view.innerHTML = `
    <div class="card"><div class="lbl">MQTT broker</div>
      <input id="mhost" class="mono" placeholder="mqtt.example.com（留空 = 不使用）" value="${esc(m.host)}">
      <div class="g2" style="margin-top:8px"><input id="mport" type="number" value="${m.port}"><label class="row"><input type="checkbox" id="mtls" ${m.tls ? 'checked' : ''}>TLS</label></div>
      <div class="g2" style="margin-top:8px"><input id="muser" class="mono" placeholder="帳號" value="${esc(m.user)}"><input id="mpass" type="password" placeholder="${m.hasPass ? '（已設定，留空不變）' : '密碼'}"></div>
      <label class="row" style="margin-top:8px"><input type="checkbox" id="mown" ${m.own ? 'checked' : ''}>訂閱 matrixbox/${esc(c.name)}/message 並發佈狀態</label>
      <p class="hint">建議為顯示器建唯讀帳號，只開放需要的 topic。${c.chip === 'ESP8266' ? '<span class="warn">ESP8266 開 TLS 會用掉約 20 KB 記憶體，同時抓 HTTPS 可能不夠。</span>' : ''}</p>
      <button class="btn primary" id="msave" style="margin-top:8px">儲存 MQTT</button></div>
    <div class="card"><div class="lbl">金鑰（卡片用 {secret:名稱} 引用，匯出時不含）</div>
      ${secrets.map(s => `<div class="kv"><span>${esc(s.name)}</span><span>${esc(s.hint)} <button class="ibtn" data-sdel="${esc(s.name)}">✕</button></span></div>`).join('') || '<p class="hint">尚無金鑰</p>'}
      <div class="g2" style="margin-top:8px"><input id="sname" class="mono" placeholder="名稱，例：owm"><input id="sval" type="password" placeholder="值"></div>
      <button class="btn" id="sadd" style="margin-top:8px">新增／更新金鑰</button></div>
    <div class="card"><div class="lbl">推播 token（給腳本用：/api/message?token=…&text=…）</div>
      <p class="hint">${c.push?.hasToken ? '已設定。重新產生會讓舊的失效。' : '尚未設定。'}</p>
      <button class="btn" id="tok">產生新的 token</button><div id="tokOut"></div></div>
    <div class="card"><div class="lbl">時間</div>
      <select id="tz">${TZ.map(([n, p]) => `<option value="${n}" ${n === c.time.tzName ? 'selected' : ''}>${n}</option>`).join('')}</select>
      <div class="lbl">NTP 伺服器</div><input id="ntp" class="mono" value="${esc(c.time.ntp)}">
      <label class="row" style="margin-top:10px"><input type="checkbox" id="non" ${c.night.on ? 'checked' : ''}>夜間自動調暗</label>
      <div class="g3" style="margin-top:8px"><input id="nfrom" type="time" value="${esc(c.night.from)}"><input id="nto" type="time" value="${esc(c.night.to)}"><input id="nbri" type="number" min="0" max="15" value="${c.night.brightness}"></div>
      <button class="btn primary" id="tsave" style="margin-top:8px">儲存時間設定</button></div>
    <div class="card"><div class="lbl">裝置</div>
      <div class="lbl">名稱（網址 http://名稱.local，重新開機後生效）</div><input id="dname" class="mono" value="${esc(c.name)}">
      <div class="lbl">變更管理密碼</div><input id="apass" type="password" placeholder="至少 6 碼">
      <button class="btn" id="dsave" style="margin-top:8px">儲存</button></div>
    <div class="card"><div class="lbl">韌體更新（.bin；檔名含 littlefs 會更新網頁檔案）</div>
      <input type="file" id="ota" accept=".bin"><div id="otaOut" class="hint"></div>
      <div class="g2" style="margin-top:10px"><button class="btn" id="reboot">重新開機</button><button class="btn danger" id="factory">恢復出廠</button></div></div>
    <p class="hint">MatrixBox ${esc(c.version)} · ${esc(c.chip)}</p>`;

  $('#msave').onclick = async () => {
    if ($('#mpass').value) await api('/api/secrets', { method: 'PUT', body: { name: '_mqtt', value: $('#mpass').value } });
    await saveConfig({ mqtt: { host: $('#mhost').value.trim(), port: +$('#mport').value || 1883, tls: $('#mtls').checked, user: $('#muser').value.trim(), own: $('#mown').checked } });
  };
  $('#sadd').onclick = async () => {
    const n = $('#sname').value.trim(); if (!/^[\w-]+$/.test(n)) return toast('名稱只能用英數、- 和 _');
    await api('/api/secrets', { method: 'PUT', body: { name: n, value: $('#sval').value } }); await sleep(300); renderSys();
  };
  $$('[data-sdel]').forEach(b => b.onclick = async () => { if (!confirm('刪除金鑰 ' + b.dataset.sdel + '？')) return; await api('/api/secrets', { method: 'PUT', body: { name: b.dataset.sdel, value: '' } }); await sleep(300); renderSys(); });
  $('#tok').onclick = async () => {
    const a = new Uint8Array(12); crypto.getRandomValues(a);
    const t = [...a].map(x => x.toString(16).padStart(2, '0')).join('');
    await api('/api/secrets', { method: 'PUT', body: { name: '_push', value: t } });
    $('#tokOut').innerHTML = `<div class="result">${t}\n只顯示這一次，請自行記下。\n範例：http://${esc(c.name)}.local/api/message?token=${t}&text=Hello</div>`;
  };
  $('#tsave').onclick = () => {
    const z = TZ.find(x => x[0] === $('#tz').value) || TZ[0];
    saveConfig({ time: { tzName: z[0], tz: z[1], ntp: $('#ntp').value.trim() || 'pool.ntp.org' }, night: { on: $('#non').checked, from: $('#nfrom').value || '22:00', to: $('#nto').value || '07:00', brightness: +$('#nbri').value || 0 } });
  };
  $('#dsave').onclick = async () => {
    if ($('#apass').value) {
      if ($('#apass').value.length < 6) return toast('密碼至少 6 碼');
      await api('/api/secrets', { method: 'PUT', body: { name: '_admin', value: $('#apass').value } });
      toast('密碼已變更，瀏覽器會要求重新登入');
    }
    if ($('#dname').value.trim() !== c.name) await saveConfig({ name: $('#dname').value.trim() });
  };
  $('#ota').onchange = e => {
    const f = e.target.files[0]; if (!f) return;
    const fd = new FormData(); fd.append(f.name.includes('littlefs') ? 'filesystem' : 'firmware', f, f.name);
    const x = new XMLHttpRequest();
    x.upload.onprogress = p => $('#otaOut').textContent = `上傳中 ${Math.round(p.loaded / p.total * 100)}%`;
    x.onload = () => $('#otaOut').textContent = x.status === 200 ? '完成，裝置重新開機中…約 20 秒後重新整理' : '失敗：' + x.responseText;
    x.open('POST', '/update' + (f.name.includes('littlefs') ? '?fs=1' : '')); x.send(fd);
  };
  $('#reboot').onclick = () => confirm('重新開機？') && control('reboot').then(() => toast('重新開機中…'));
  $('#factory').onclick = () => confirm('清除所有設定、卡片、金鑰並回到初次設定？') && control('factory').then(() => toast('已清除，請重新連上 MatrixBox 的 Wi-Fi 熱點'));
}

// ------------------------------------------------------------------ boot
(async () => {
  try {
    await loadAll();
    const q = new URLSearchParams(location.search);          // deep links: ?tab=cards  ?edit=2  ?rule=0
    await go(q.get('tab') || 'home');
    if (q.has('edit')) editCard(+q.get('edit'));
    if (q.has('rule')) editRule(+q.get('rule'));
  }
  catch (e) { view.innerHTML = `<div class="card"><p>無法連線到 MatrixBox：${esc(e.message)}</p></div>`; }
})();
