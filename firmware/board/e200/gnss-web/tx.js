'use strict';
(() => {
  const $ = (id) => document.getElementById(id);
  const inputs = $('scene').elements, map = $('track-map');
  const route = [];
  let view = [0, 0, 360, 180], snapshot = null, working = false, error = '', requestSequence = 0;
  const active = ['accepted', 'running', 'draining', 'stopping'];
  const labels = {idle: '空闲，未启动发射。', accepted: '配置已接受，等待板端启动。',
    running: 'FPGA 已确认开始发送。', draining: 'DAC 已排空，等待核对停机。',
    stopping: '停止请求已接受，等待板端确认。', done: '发送完成，板端已确认静音。',
    stopped: '发送已停止。', failed: '本次发送未完成。', cleanup_unconfirmed: '未确认停机清理，后续启动已禁止。',
    unavailable: '当前没有可用的导航 TX 服务。', link_not_configured: '板端尚未配置传导链路。',
    below_link_floor: '设置低于当前链路允许的最小衰减。', busy: '已有一次发送在运行。', no_matching_run: '当前运行已变化，请查看板端状态。'};
  const reason = {deadline: '板端超时', preflight: '未通过板端检查（时钟、设备占用或场景参数）',
    evidence: '运行回执不完整或顺序错误', runner_failed: '板端执行失败',
    user_stop: '手动停止', cleanup: '停机未确认'};
  function inputPoint() {
    return ['lat', 'lon', 'height_m'].every((key) => inputs[key].reportValidity()) ?
      ['lat', 'lon', 'height_m'].map((key) => inputs[key].valueAsNumber) : null;
  }
  function setView(v) {
    const w = Math.min(360, Math.max(.001, v[2])), h = w / 2;
    view = [Math.max(0, Math.min(360 - w, v[0])), Math.max(0, Math.min(180 - h, v[1])), w, h];
    map.setAttribute('viewBox', view.join(' '));
    renderTrack();
  }
  function zoom(factor, x = view[0] + view[2] / 2, y = view[1] + view[3] / 2) {
    setView([x - (x - view[0]) * factor, y - (y - view[1]) * factor, view[2] * factor]);
  }
  function xy(event) {
    return new DOMPoint(event.clientX, event.clientY).matrixTransform(map.getScreenCTM().inverse());
  }
  function renderTrack() {
    $('track-line').setAttribute('points', route.map(([lat, lon]) => `${lon + 180},${90 - lat}`).join(' '));
    const dots = $('map-points'), list = $('track-points');
    dots.replaceChildren(); list.replaceChildren();
    for (const [lat, lon, alt] of route) {
      const circle = document.createElementNS('http://www.w3.org/2000/svg', 'circle');
      for (const [key, value] of Object.entries({cx: lon + 180, cy: 90 - lat, r: view[2] / 115, fill: '#174fad'}))
        circle.setAttribute(key, value);
      dots.append(circle);
      const item = document.createElement('li');
      item.textContent = `${lat.toFixed(7)}, ${lon.toFixed(7)} · ${alt} m`;
      list.append(item);
    }
  }
  function add(point) {
    if (!point || route.length >= 16) return;
    const previous = route.at(-1);
    if (previous?.every((value, i) => value === point[i])) return;
    route.push(point); renderTrack();
  }
  $('tx-mode').addEventListener('change', () => { $('track-panel').hidden = $('tx-mode').value !== 'track'; });
  $('map-center').onclick = () => {
    const p = inputPoint();
    if (p) setView([p[1] + 179.995, 89.9975 - p[0], .01]);
  };
  $('map-world').onclick = () => setView([0, 0, 360]);
  $('map-more').onclick = () => zoom(.5);
  $('map-less').onclick = () => zoom(2);
  $('track-add').onclick = () => add(inputPoint());
  $('track-undo').onclick = () => { route.pop(); renderTrack(); };
  $('track-reset').onclick = () => { route.length = 0; renderTrack(); };
  map.addEventListener('click', (event) => {
    if (!inputs.height_m.reportValidity()) return;
    const {x, y} = xy(event);
    if (x >= 0 && x <= 360 && y >= 0 && y <= 180)
      add([+(90 - y).toFixed(7), +(x - 180).toFixed(7), inputs.height_m.valueAsNumber]);
  });
  map.addEventListener('mousemove', (event) => {
    const {x, y} = xy(event);
    $('map-cursor').textContent = `纬度 ${(90 - y).toFixed(6)}°，经度 ${(x - 180).toFixed(6)}° · Natural Earth 海岸线`;
  });
  map.addEventListener('wheel', (event) => {
    event.preventDefault();
    const {x, y} = xy(event);
    zoom(event.deltaY < 0 ? .5 : 2, x, y);
  }, {passive: false});

  function render() {
    const r = snapshot;
    $('tx-start').disabled = working || !r?.link_enabled || [...active, 'cleanup_unconfirmed', 'unavailable'].includes(r.state);
    $('tx-stop').disabled = working || !r?.run_id || !active.includes(r.state) || r.state === 'stopping';
    const lines = [error, r ? labels[r.state] || '板端状态未知。' : '正在读取板端状态…'];
    if (r && 'link_enabled' in r) lines.push(r.link_enabled ? `链路最小 TX1 衰减：${r.min_attenuation_mdb / 1000} dB` : '链路尚未启用，不能发射。');
    if (r?.run_id) {
      lines.push(`运行编号：${r.run_id} · ${r.mode === 'track' ? `轨迹 ${r.points} 点` : '静态点'} · ${r.duration_s} 秒`,
        `${r.lat}°, ${r.lon}°${r.mode === 'track' ? ` → ${r.end_lat}°, ${r.end_lon}°` : ` · 椭球高 ${r.height_m} m`}`,
        `TX1 衰减：设置 ${r.attenuation_mdb / 1000} dB，寄存器回读 ${r.attenuation_readback_mdb == null ? '—' : `${r.attenuation_readback_mdb / 1000} dB`}`,
        `FPGA 启动：${r.armed ? '已确认' : '未确认'} · DAC 排空：${r.drained ? '已确认' : '未确认'} · 停机清理：${({confirmed: '已确认', unconfirmed: '未确认', not_started: '未执行', pending: '等待'})[r.cleanup] || '未知'}`);
    }
    if (reason[r?.reason]) lines.push(reason[r.reason]);
    $('tx-report').textContent = lines.filter(Boolean).join('\n');
  }
  async function command(body) {
    const control = new AbortController();
    const timeout = setTimeout(() => control.abort(), 4000);
    try {
      const response = await fetch('/cgi-bin/tx', {cache: 'no-store', signal: control.signal,
        ...(body ? {method: 'POST', headers: {'Content-Type': 'application/vnd.e200.tx'}, body} : {})});
      return {ok: response.ok, data: await response.json()};
    } finally { clearTimeout(timeout); }
  }
  async function refresh() {
    if (working) return;
    const sequence = ++requestSequence;
    try {
      const {data} = await command();
      if (sequence === requestSequence) snapshot = data;
    } catch {
      if (sequence === requestSequence) snapshot = {state: 'unavailable'};
    }
    render();
  }
  async function send(body) {
    if (working) return;
    working = true; ++requestSequence; error = ''; render();
    try {
      const {ok, data} = await command(body);
      if (ok) snapshot = data;
      else error = labels[data.state] || '板端未接受请求，请检查输入。';
    } catch { error = '请求回执未收到。不会自动重试，请以板端状态为准。'; }
    finally { working = false; render(); await refresh(); }
  }
  $('tx-start').onclick = () => {
    const duration = inputs.duration_s, attenuation = inputs.attenuation_db;
    if (!duration.reportValidity() || !attenuation.reportValidity()) return;
    const time = duration.valueAsNumber, mdb = Math.round(1000 * attenuation.valueAsNumber);
    if (snapshot?.link_enabled && mdb < snapshot.min_attenuation_mdb) { error = labels.below_link_floor; render(); return; }
    if ($('tx-mode').value === 'track') {
      if (route.length < 2 || time < 60) {
        error = '轨迹需要至少两个点，时长至少 60 秒。'; render(); return;
      }
      send(['track', time, mdb, ...route.flat()].join(','));
    } else {
      const point = inputPoint();
      if (point) send(['start', ...point, time, mdb].join(','));
    }
  };
  $('tx-stop').onclick = () => { if (snapshot?.run_id) send(`stop,${snapshot.run_id}`); };
  async function poll() { await refresh(); setTimeout(poll, 1000); }
  poll();
})();
