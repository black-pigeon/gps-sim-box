'use strict';
const $ = (id) => document.getElementById(id);
const form = $('scene-form');
const statusNames = {preparing: '准备中', output: '模拟输出', stopping: '停止中', completed: '已完成', stopped: '已停止', fault: '故障'};
const reasons = {duration_elapsed: '时长到期', operator_stop: '手动停止', executor_restart: '执行器重启，未恢复任务'};
const editable = ['name', 'lat', 'lon', 'height_m', 'epoch', 'duration_s', 'attenuation_db'];
let state = null, current = null, permit = null, dirty = true, busy = false, offline = false;
let requestSequence = 0, appliedSequence = 0;
const message = (text) => { $('message').textContent = text; };
const label = (job) => statusNames[job.status] || '状态未知';

// Browser-generated IDs are for deduplication and scene keys, not authentication.
function newId() {
  return Array.from(crypto.getRandomValues(new Uint8Array(16)), b => b.toString(16).padStart(2, '0')).join('');
}

async function request(path, payload) {
  const options = {cache: 'no-store', credentials: 'same-origin', signal: AbortSignal.timeout(4500)};
  if (payload !== undefined) Object.assign(options, {
    method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify(payload),
  });
  const response = await fetch(path, options);
  if (!response.ok) {
    const data = await response.json().catch(() => ({}));
    throw new Error(data.error || `请求失败 (${response.status})`);
  }
  return response.json();
}

function render() {
  const active = state?.active;
  const recent = active || state?.history[0];
  $('task-state').textContent = offline ? '模拟 · 服务失联' : `模拟 · ${recent ? label(recent) : '空闲'}`;
  $('task-details').textContent = offline ? '画面不是执行器当前状态。' : recent
    ? `${recent.scene.name} · ${recent.elapsed_s ?? '—'}/${recent.scene.duration_s} 秒 · ${recent.scene.attenuation_db} dB 设定${recent.reason ? ` · ${reasons[recent.reason] || recent.reason}` : ''}`
    : '尚无任务。';
  $('progress').max = recent?.scene.duration_s || 1;
  $('progress').value = offline ? 0 : recent?.elapsed_s || 0;
  const enabled = Boolean(state && !busy && !offline);
  $('save').disabled = !enabled;
  $('preflight').disabled = !enabled || !current || dirty || Boolean(active);
  $('start').disabled = !enabled || !permit || Boolean(active) || performance.now() >= permit.expires;
  $('stop').disabled = !enabled || !active || !['preparing', 'output'].includes(active.status);
  $('copy').disabled = !enabled || !current;
  $('saved').disabled = busy;
  for (const key of editable) form.elements[key].disabled = busy;
}

async function refresh() {
  const sequence = ++requestSequence;
  try {
    const result = await request('/api/state');
    if (sequence < appliedSequence) return;
    appliedSequence = sequence;
    offline = false;
    state = result;
    if (current && !state.scenes.some(s => s.id === current.id && s.revision === current.revision)) {
      permit = null;
      dirty = true;
    }
    const saved = $('saved');
    const sceneKey = current?.id || '';
    saved.replaceChildren(new Option('选择场景', ''), ...state.scenes.map(s => new Option(s.name, s.id)));
    saved.value = sceneKey;
    const entries = state.history.map(job => {
      const item = document.createElement('details');
      const summary = document.createElement('summary');
      summary.textContent = `${job.scene.name} · ${label(job)} · ${job.id.slice(0, 8)}`;
      const body = document.createElement('pre');
      body.textContent = job.events.map(event => `${event.logged_at}  模拟 · ${statusNames[event.status]}`).join('\n');
      item.append(summary, body);
      item.open = $('history').querySelector(`[data-id="${job.id}"]`)?.open || false;
      item.dataset.id = job.id;
      return item;
    });
    if (entries.length) $('history').replaceChildren(...entries);
  } catch {
    if (sequence < appliedSequence) return;
    appliedSequence = sequence;
    offline = true;
    permit = null;
  }
  render();
}

async function action(fn) {
  if (busy || offline) return;
  busy = true;
  render();
  try {
    await fn();
    await refresh();
  } catch (error) {
    message(error.message);
  } finally {
    busy = false;
    render();
  }
}

function collect() {
  // Disabled controls are intentionally ignored by FormData, but their values remain readable.
  const scene = Object.fromEntries(editable.map(key => [key, form.elements[key].value]));
  for (const key of ['lat', 'lon', 'height_m', 'duration_s', 'attenuation_db']) scene[key] = Number(scene[key]);
  return {...scene, dataset: 'sim-fixture'};
}

form.addEventListener('input', () => { dirty = true; permit = null; render(); });
form.addEventListener('submit', event => {
  event.preventDefault();
  action(async () => {
    permit = null;
    current = await request('/api/scenes', {id: current?.id || newId(), scene: collect()});
    form.elements.epoch.value = current.epoch;
    dirty = false;
    message('场景已保存，未启动任务。');
  });
});
$('saved').addEventListener('change', event => {
  current = state?.scenes.find(scene => scene.id === event.target.value) || null;
  if (current) for (const key of editable) form.elements[key].value = current[key];
  dirty = !current;
  permit = null;
  render();
});
$('copy').addEventListener('click', () => {
  if (!current) return;
  form.elements.name.value = `${form.elements.name.value.slice(0, 75)} 副本`;
  current = null;
  $('saved').value = '';
  dirty = true;
  permit = null;
  message('修改后保存为新场景。');
  render();
});
$('preflight').addEventListener('click', () => action(async () => {
  const response = await request('/api/preflight', {id: current.id, revision: current.revision});
  permit = {token: response.token, expires: performance.now() + response.expires_in_s * 1000, requestId: newId()};
  message(`模拟预检通过，有效期 ${response.expires_in_s} 秒。未启动任务。`);
}));
$('start').addEventListener('click', () => action(async () => {
  if (!permit || performance.now() >= permit.expires) throw new Error('请重新预检。');
  await request('/api/start', {token: permit.token, request_id: permit.requestId});
  permit = null;
  message('已接受模拟任务，不触发射频。');
}));
$('stop').addEventListener('click', () => action(async () => {
  await request('/api/stop', {id: state.active.id});
  message('已提交模拟停止。');
}));

function trackSegments(xml) {
  if (/<!DOCTYPE/i.test(xml)) throw new Error('GPX 不允许 XML 文档类型声明。');
  const documentNode = new DOMParser().parseFromString(xml, 'application/xml');
  if (documentNode.documentElement.localName !== 'gpx' || documentNode.querySelector('parsererror')) {
    throw new Error('GPX 格式无效。');
  }
  const segments = [];
  let count = 0, first = Infinity, last = -Infinity;
  for (const segment of documentNode.getElementsByTagNameNS('*', 'trkseg')) {
    const points = [];
    for (const node of segment.children) {
      if (node.localName !== 'trkpt') continue;
      const lat = Number(node.getAttribute('lat') ?? NaN), lon = Number(node.getAttribute('lon') ?? NaN);
      if (!node.getAttribute('lat')?.trim() || !node.getAttribute('lon')?.trim() || !(lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)) throw new Error('轨迹点坐标无效。');
      if (++count > 5000) throw new Error('最多预览 5000 个轨迹点。');
      points.push([lon, lat]);
      const ts = Date.parse([...node.children].find(child => child.localName === 'time')?.textContent || '');
      if (Number.isFinite(ts)) { first = Math.min(first, ts); last = Math.max(last, ts); }
    }
    if (points.length) segments.push(points);
  }
  if (!count) throw new Error('文件没有轨迹点。');
  const span = Number.isFinite(first) ? `${new Date(first).toISOString()} → ${new Date(last).toISOString()}` : '无时间戳';
  return {segments, count, span};
}

function draw(segments) {
  const canvas = $('track'), ctx = canvas.getContext('2d');
  const points = segments.flat(), xs = points.map(p => p[0]), ys = points.map(p => p[1]);
  const minX = Math.min(...xs), maxX = Math.max(...xs), minY = Math.min(...ys), maxY = Math.max(...ys);
  const scale = Math.min((canvas.width - 32) / (maxX - minX || 1), (canvas.height - 32) / (maxY - minY || 1));
  const x = lon => canvas.width / 2 + (lon - (minX + maxX) / 2) * scale;
  const y = lat => canvas.height / 2 - (lat - (minY + maxY) / 2) * scale;
  ctx.clearRect(0, 0, canvas.width, canvas.height);
  ctx.strokeStyle = ctx.fillStyle = '#09716b';
  ctx.lineWidth = 2;
  for (const points of segments) {
    ctx.beginPath();
    ctx.moveTo(x(points[0][0]), y(points[0][1]));
    points.slice(1).forEach(([lon, lat]) => ctx.lineTo(x(lon), y(lat)));
    ctx.stroke();
    ctx.fillRect(x(points[0][0]) - 2, y(points[0][1]) - 2, 4, 4);
  }
  canvas.hidden = false;
}

let trackSelection = 0;
$('gpx').addEventListener('change', async event => {
  const selection = ++trackSelection;
  const file = event.target.files[0];
  $('track').hidden = true;
  $('gpx-summary').textContent = '';
  if (!file) return;
  try {
    if (file.size > 1048576) throw new Error('GPX 预览上限为 1 MiB。');
    const xml = await file.text();
    if (selection !== trackSelection) return;
    const track = trackSegments(xml);
    draw(track.segments);
    $('gpx-summary').textContent = `${track.count} 点 · ${track.span} · 经纬度示意，无底图`;
  } catch (error) {
    if (selection === trackSelection) $('gpx-summary').textContent = error.message;
  }
});

$('save').disabled = true;
async function poll() {
  if (!busy) await refresh();
  setTimeout(poll, 750);
}
poll();
