'use strict';

const $ = id => document.getElementById(id);
const text = (id, value) => { if ($(id).textContent !== value) $(id).textContent = value; };
const fmt = (value, digits, suffix = '') => Number.isFinite(value) ? value.toFixed(digits) + suffix : '—';
const svg = (tag, attrs) => {
  const element = document.createElementNS('http://www.w3.org/2000/svg', tag);
  for (const [key, value] of Object.entries(attrs)) element.setAttribute(key, value);
  return element;
};
const systems = ['G', 'S', 'E', 'C', 'I', 'J', 'R', 'N'];
const nameOf = s => ((systems[s.gnssid] ?? 'PRN ') + (s.svid ?? s.PRN));
const signalOf = s => s.sigid == null ? nameOf(s) : `${nameOf(s)} / ${s.sigid}`;
const states = {waiting: '等待接收机数据', live: '实时接收', stale: '接收机数据已过期', ended: '数据流已断开'};

function renderSignals(sky, note) {
  const rows = [], markers = [], plotted = new Set();
  const sats = [...(sky?.satellites ?? [])]
    .sort((a, b) => Number(b.used) - Number(a.used) || (b.ss ?? -1) - (a.ss ?? -1));
  for (const s of sats) {
    const row = document.createElement('tr');
    if (s.used) row.className = 'used';
    row.insertCell().textContent = signalOf(s);
    const strength = row.insertCell();
    if (Number.isFinite(s.ss)) {
      const container = document.createElement('div');
      container.className = 'strength';
      const meter = document.createElement('meter');
      meter.min = 0; meter.max = 60; meter.value = Math.min(s.ss, 60);
      meter.setAttribute('aria-label', `${signalOf(s)} C/N₀`);
      container.append(meter, fmt(s.ss, 0));
      strength.append(container);
    } else strength.textContent = '—';
    row.insertCell().textContent = fmt(s.az, 0, '°');
    row.insertCell().textContent = fmt(s.el, 0, '°');
    const used = row.insertCell(); used.dataset.used = String(s.used);
    used.textContent = s.used ? '参与' : '—';
    rows.push(row);
    const name = nameOf(s);
    if (Number.isFinite(s.az) && Number.isFinite(s.el) && !plotted.has(name)) {
      const radius = 104 * (1 - s.el / 90), az = s.az * Math.PI / 180;
      const mark = svg('g', {transform: `translate(${140 + radius * Math.sin(az)} ${140 - radius * Math.cos(az)})`, class: s.used ? 'used' : 'seen'});
      const title = svg('title', {}); title.textContent = `${name} · 仰角 ${s.el}° · 方位角 ${s.az}°`;
      const label = svg('text', {x: 0, y: 3}); label.textContent = name;
      mark.append(title, svg('circle', {cx: 0, cy: 0, r: 11}), label);
      markers.push(mark); plotted.add(name);
    }
  }
  if (rows.length === 0) {
    const row = document.createElement('tr');
    const cell = row.insertCell(); cell.colSpan = 5; cell.textContent = note;
    rows.push(row);
  }
  $('sat-table').replaceChildren(...rows);
  $('sat-markers').replaceChildren(...markers);
  text('sat-note', sats.length ? `当前天空图绘制 ${plotted.size} 颗有方位角与仰角的卫星` : note);
}

function render(data) {
  const replay = data.source === 'replay', inactive = !replay && data.stream === 'ended';
  const tpv = inactive || data.tpv_stale ? null : data.tpv;
  const sky = inactive || data.sky_stale ? null : data.sky;
  const fix = tpv?.mode >= 2 && Number.isFinite(tpv.lat) && Number.isFinite(tpv.lon);
  text('source', replay ? `离线记录 · ${data.device}` : `实时输入 · E316 ${data.device}`);
  $('stream').dataset.kind = replay ? 'replay' : data.stream;
  text('stream', replay ? (data.stream === 'ended' ? '回放结束 · 历史记录' : '离线回放 · 非实时') : states[data.stream]);
  $('fix').dataset.kind = fix ? 'ok' : '';
  text('fix', fix ? `${tpv.mode}D 定位` : tpv ? (tpv.mode >= 2 ? '等待坐标' : '未定位') : '—');
  text('fix-detail', tpv ? '接收机 TPV 报文' : data.tpv ? '定位报文已过期或断流' : '等待定位报文');
  text('sat-count', sky && (sky.uSat != null || sky.nSat != null) ? `${sky.uSat ?? '—'} / ${sky.nSat ?? '—'}` : '—');
  text('accuracy', fix ? fmt(tpv.eph, 2, ' m') : '—');
  text('vertical-accuracy', fix && Number.isFinite(tpv.epv) ? `估计垂直误差 ${fmt(tpv.epv, 2, ' m')}` : '接收机报告 · 非实测偏差');
  text('pdop', fmt(sky?.pdop, 2));
  text('other-dop', sky ? `HDOP ${fmt(sky.hdop, 2)} / VDOP ${fmt(sky.vdop, 2)}` : '卫星几何因子');
  text('lat', fix ? fmt(tpv.lat, 7, '°') : '—');
  text('lon', fix ? fmt(tpv.lon, 7, '°') : '—');
  text('hae', fix ? fmt(tpv.altHAE, 2, ' m') : '—');
  text('msl', fix ? fmt(tpv.altMSL, 2, ' m') : '—');
  text('speed', fix ? fmt(tpv.speed, 2, ' m/s') : '—');
  text('track', fix ? fmt(tpv.track, 1, '°') : '—');
  text('gnss-time', tpv?.time ?? '—');
  text('host-time', data.received_at ? `${data.received_at.replace('+00:00', 'Z')} · ${fmt(data.age_s, 1, ' s 前')}` : '—');
  const satNote = sky ? (sky.satellite_detail === 'empty' ? '本次 SKY 报告没有卫星明细' : '已收到 SKY，本次未提供卫星明细')
    : data.sky ? '卫星报文已过期或断流' : '等待 SKY 卫星报文';
  renderSignals(sky, satNote);
}

async function poll() {
  try {
    const response = await fetch('/api/status', {cache: 'no-store', signal: AbortSignal.timeout(2500)});
    if (!response.ok) throw new Error('HTTP status unavailable');
    render(await response.json());
  } catch {
    render({source: 'e316', device: '—', stream: 'ended', tpv_stale: true, sky_stale: true});
    $('stream').dataset.kind = 'error'; text('stream', '网页服务不可用');
  } finally {
    setTimeout(poll, 850);
  }
}

poll();
