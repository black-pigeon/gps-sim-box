'use strict';
(() => {
  const t = E200Language.text;
  const $ = (id) => document.getElementById(id);
  const inputs = $('scene').elements;
  const signal = $('tx-signal'), mode = $('tx-mode');
  const b1iSource = $('b1i-source');
  let b1iReady = false, b1iAutoTime = false, b1iUploading = false, restoredB1i = null;
  let b1iUploadVersion = 0, b1iPreview = null;
  let snapshot = null, working = false, error = null, requestSequence = 0;
  let txAvailable = false, restoredTrackId = null;
  let clockState = null, clockDraft = false, clockWorking = false, clockNotice = null;
  const uploadNotices = new Map();
  function showUploadNotice(element, message) {
    uploadNotices.set(element, message);
    element.textContent = message();
  }
  const active = ['accepted', 'running', 'draining', 'stopping'];
  const labels = () => ({idle: t("Idle. Transmission has not started.", '空闲，未启动发射。'), accepted: t("Configuration accepted. Waiting for the device to start.", '配置已接受，等待板端启动。'),
    running: t("FPGA confirmed transmission has started.", 'FPGA 已确认开始发送。'), draining: t("DAC drained. Waiting for shutdown confirmation.", 'DAC 已排空，等待核对停机。'),
    stopping: t("Stop requested. Waiting for device confirmation.", '停止请求已接受，等待板端确认。'), done: t("Transmission finished. The device confirmed mute.", '发送完成，板端已确认静音。'),
    stopped: t("Transmission stopped.", '发送已停止。'), failed: t("Transmission did not complete.", '本次发送未完成。'), cleanup_unconfirmed: t("Shutdown cleanup unconfirmed. Further starts are blocked.", '未确认停机清理，后续启动已禁止。'),
    unavailable: t("Navigation TX service unavailable.", '当前没有可用的导航 TX 服务。'), link_not_configured: t("The shielded RF path has not been configured.", '板端尚未配置屏蔽链路。'),
    below_link_floor: t("The setting is below the minimum attenuation for this RF path.", '设置低于当前链路允许的最小衰减。'), attenuation_busy: t("Attenuation adjustment is unavailable. Wait for readback or for transmission to start.", '当前无法调整衰减，等待上一笔回读或进入发送状态。'), busy: t("A transmission is already active.", '已有一次发送在运行。'), no_matching_run: t("The active run has changed. Check device status.", '当前运行已变化，请查看板端状态。')});
  const reason = () => ({deadline: t("Device timed out", '板端超时'), preflight: t("RF path or scene preflight failed", '未通过发送链或场景检查'),
    evidence: t("Run acknowledgments were incomplete or out of order", '运行回执不完整或顺序错误'), runner_failed: t("Device execution failed", '板端执行失败'),
    nav_expired: t("The ephemeris does not cover the remaining simulation time", '当前星历无法覆盖后续模拟时间'),
    track_coverage: t("Too few satellites cover the full route. Select a different ephemeris.", '所选星历没有足够的卫星覆盖整条轨迹，请更换星历。'),
    b1i_nav: t("BeiDou ephemeris unavailable. Change the source or upload again.", '北斗星历不可用，可切换星历来源或重新上传。'),
    b1i_time: t("The ephemeris lacks usable BDUT or complete leap-second data, or its time is out of range. Select another file.", '星历没有可用的 BDUT 与完整闰秒数据，或时间超出支持范围。请更换星历文件。'),
    b1i_changed: t("The ephemeris changed. Check coverage again before starting.", '星历已变化，本次未发送；请重新检查星历覆盖后再开始。'),
    b1i_duration: t("The route exceeds the fixed BeiDou ephemeris window (up to about 2 hours). Shorten or split it.", '轨迹超过当前北斗固定星历窗口（最多约 2 小时），请缩短或拆分路线。'),
    b1i_coverage: t("Too few BeiDou satellites are available at this location. Change the coordinates or ephemeris.", '当前坐标没有足够的可用北斗卫星。请更换坐标或星历。'),
    user_stop: t("Stopped by operator", '手动停止'), cleanup: t("Shutdown unconfirmed", '停机未确认')});
  const clockModes = () => ({manual: t("Manual DAC", '手动 DAC'), '10mhz': t("10 MHz automatic", '10 MHz 自动'), pps: t("PPS automatic", 'PPS 自动')});
  const clockErrors = () => ({clock_busy: t("Clock settings cannot be changed right now.", '当前无法修改时钟。'), clock_unsupported: t("The current bitstream does not support clock settings.", '当前位流不支持时钟配置。'),
    clock_unconfirmed: t("Clock update unconfirmed. Check readback.", '时钟写入未确认，请查看回读。')});
  function canStart() {
    return txAvailable && snapshot?.link_enabled && !active.includes(snapshot.state) &&
      snapshot.cleanup !== 'unconfirmed' && snapshot.state !== 'cleanup_unconfirmed';
  }
  function renderClock() {
    const clock = clockState?.clock;
    const supported = !!clockModes()[clock?.mode];
    const editable = supported && !clockWorking && !working && txAvailable &&
      !active.includes(snapshot?.state) && snapshot?.cleanup !== 'unconfirmed';
    const mode = $('tx-clock-mode'), dac = $('tx-clock-dac');
    $('tx-clock-controls').hidden = !supported;
    mode.disabled = dac.disabled = $('tx-clock-apply').disabled = !editable;
    if (supported && !clockDraft) mode.value = clock.mode;
    if (!clockDraft) dac.value = clock?.dac ?? '';
    $('tx-clock-input').hidden = mode.value !== 'manual';
    const warnings = [];
    if (clock?.mode !== 'manual' && clock) {
      if (!clock.valid) warnings.push(clock.holdover ? t("Reference missing, holding DAC", '参考缺失，保持 DAC') : t("Invalid reference", '参考无效'));
      if (!clock.locked || !clock.valid || clock.reference !== clock.mode) warnings.push(t("PLL unlocked", 'PLL 未锁定'));
      if (clock.limited) warnings.push(t("DAC reached the automatic adjustment limit", 'DAC 达到自动调节限值'));
    }
    if (clock && clock.dac == null) warnings.push(t("DAC not initialized", 'DAC 未初始化'));
    if (clock?.dac_busy) warnings.push(t("DAC busy", 'DAC 正忙'));
    const status = supported ? `${clockModes()[clock.mode]}${warnings.length ? ` · ${warnings.join(t(', ', '、'))}` :
      clock.mode === 'manual' ? '' : t(" · PLL locked", ' · PLL 已锁定')}` :
      clock || clockState?.state === 'unsupported' ? t("The current bitstream does not support clock settings.", '当前位流不支持时钟配置。') : t("Clock status unavailable.", '时钟状态暂不可用。');
    $('tx-clock-report').textContent = [status, clockNotice?.()].filter(Boolean).join(' ');
    $('tx-board-reference').textContent = clock ? `${clock.reference === 'pps' ? 'PPS' : '10 MHz'} · ${clock.valid ? t("valid", '有效') : t("invalid", '无效')}` +
      (Number.isFinite(clock.error_ppb) ? ` · ${clock.error_ppb} ppb` : '') : '—';
    $('tx-board-dac').textContent = clock?.dac == null ? '—' : String(clock.dac);
  }
  $('tx-clock-mode').onchange = () => { clockDraft = true; renderClock(); };
  $('tx-clock-dac').oninput = () => { clockDraft = true; };
  $('tx-clock-apply').onclick = async () => {
    if ($('tx-clock-apply').disabled) return;
    const mode = $('tx-clock-mode').value, dac = $('tx-clock-dac');
    if (!clockModes()[mode] || (mode === 'manual' && !dac.reportValidity())) return;
    clockWorking = true; clockNotice = null; renderClock();
    try {
      const {ok, data} = await command(mode === 'manual' ? `clock,manual,${dac.valueAsNumber}` : `clock,${mode}`, true);
      if (ok) { clockDraft = false; clockNotice = () => t("Device confirmed the settings.", '板端已确认配置。'); }
      else clockNotice = () => clockErrors()[data.state] || t("Device rejected the clock settings.", '板端拒绝时钟配置。');
    } catch { clockNotice = () => t("No clock acknowledgment. Check device readback.", '未收到时钟回执，请查看板端回读。'); }
    finally { clockWorking = false; renderClock(); }
  };
  async function pollClock() {
    if (!clockWorking) {
      try {
        const {ok, data} = await command(undefined, true);
        clockState = ok ? data : null;
      } catch { clockState = null; }
      renderClock();
    }
    setTimeout(pollClock, 2000);
  }
  const b1iBuiltin = () => b1iSource.value !== 'upload';
  const b1iReport = $('b1i-report');
  const b1iTrackKey = (track) => track ? `track,${track.flat().join(',')}` : null;
  const b1iKey = (coordinates) => `${b1iBuiltin() ? 'builtin' : b1iUploadVersion},${coordinates}`;
  function renderB1i(show, locked) {
    const builtin = b1iBuiltin();
    const tracking = mode.value === 'track';
    const point = show && !locked && !tracking ? sceneMap.readStatic(false) : null;
    const track = show && !locked && tracking ? sceneMap.readTrack() : null;
    const coordinates = tracking ? b1iTrackKey(track) : point?.join(',');
    $('b1i-custom').hidden = builtin;
    const key = coordinates && (builtin || (b1iReady && b1iAutoTime && !b1iUploading)) ? b1iKey(coordinates) : null;
    if (key !== b1iPreview?.key && (key || b1iPreview)) {
      const previous = b1iPreview;
      if (previous) { clearTimeout(previous.timer); previous.control.abort(); }
      b1iPreview = key ? {key, control: new AbortController()} : null;
      if (b1iPreview) {
        const preview = b1iPreview;
        preview.timer = setTimeout(async () => {
          const timeout = setTimeout(() => preview.control.abort(), tracking ? 12000 : 4000);
          try {
            const query = `${builtin ? 'builtin,' : ''}${coordinates}`;
            const response = await fetch(`/cgi-bin/nav?b1i,${query}`, {cache: 'no-store', signal: preview.control.signal});
            preview.result = await response.json();
            if (preview.result.state === 'ready' && (!/^[0-9a-f]{32}$/.test(preview.result.revision) ||
                (tracking && !(Number.isInteger(preview.result.track_duration_s) && preview.result.track_duration_s > 0))))
              preview.result = {state: 'unavailable'};
          } catch { preview.result = {state: 'unavailable'}; }
          finally { clearTimeout(timeout); }
          if (b1iPreview === preview) render();
        }, 250);
      }
    }
    const result = b1iPreview?.result;
    if (!show || locked) b1iReport.textContent = '';
    else if (!builtin && b1iUploading) b1iReport.textContent = t("Validating ephemeris…", '正在校验星历…');
    else if (!builtin && !b1iReady) b1iReport.textContent = t("Upload a BeiDou navigation file first.", '请先上传北斗星历。');
    else if (!builtin && !b1iAutoTime) b1iReport.textContent = reason().b1i_time;
    else if (!coordinates) b1iReport.textContent = tracking ? t("Add at least two distinct waypoints.", '请添加至少两个不同航点。') : t("Select a point on the map.", '请在地图选点。');
    else if (!result) b1iReport.textContent = tracking ? t("Checking BeiDou ephemeris coverage for the full route…", '正在检查整条北斗轨迹的星历覆盖…') :
      builtin ? t("Checking BeiDou ephemeris coverage…", '正在检查北斗星历覆盖…') : t("Calculating the BeiDou simulation start time…", '正在计算北斗仿真起点…');
    else if (result.state === 'ready') {
      b1iReport.textContent = t(
        `${builtin ? 'Fixed replay start' : 'Recommended start'}: BDT week ${result.bdt_week} · ${result.bdt_sow} s into the week · ${result.channels} satellites.`,
        `${builtin ? '固定回放起点' : '推荐起点'}：BDT 周 ${result.bdt_week} · 周内秒 ${result.bdt_sow} · ${result.channels} 颗卫星。`);
      if (tracking) b1iReport.textContent += t(
        ` Device estimate: ${result.track_duration_s} s total. The final position is held after arrival.`,
        ` 板端预计总用时 ${result.track_duration_s} 秒，到站后继续保持终点。`);
    } else if (tracking && result.state === 'b1i_coverage') {
      const detail = result.coverage_s ?
        t(`Coverage drops at about ${result.coverage_s} s.`, `约在第 ${result.coverage_s} 秒失去覆盖。`) :
        t('Coverage is insufficient at the start.', '起点覆盖不足。');
      b1iReport.textContent = t(
        `At least 4 common satellites must cover the entire route. ${detail} Change the ephemeris or shorten the route.`,
        `当前星历无法维持至少 4 颗共同卫星覆盖整条轨迹。${detail}请更换星历或缩短路线。`);
    } else b1iReport.textContent = reason()[result.state] || t("Could not check coverage. Select the scene again and retry.", '无法检查星历覆盖；请重新选点后再试。');
    return !!coordinates && result?.state === 'ready';
  }
  function render() {
    const r = snapshot;
    const b1i = signal.value === 'b1i';
    const locked = working || active.includes(r?.state) || r?.cleanup === 'unconfirmed';
    signal.disabled = locked || !txAvailable;
    mode.disabled = (b1i && locked) ||
      (active.includes(r?.state) && r.mode === 'track' && restoredTrackId !== null);
    $('gps-nav-panel').hidden = b1i;
    $('b1i-nav-panel').hidden = !b1i;
    $('b1i-nav-panel').disabled = locked;
    renderClock();
    const b1iCanStart = renderB1i(b1i, locked);
    $('tx-start').disabled = working || !canStart() || !sceneMap.ready() || (b1i && !b1iCanStart);
    $('tx-stop').disabled = working || !r?.run_id || !active.includes(r.state) || r.state === 'stopping';
    $('tx-atten').disabled = working || r?.state !== 'running' || !r.link_enabled || r.pending_attenuation_mdb != null;
    const lines = [error?.(), r ? labels()[r.state] || t("Unknown device status.", '板端状态未知。') : t("Reading device status…", '正在读取板端状态…')];
    if (!txAvailable && r) lines.push(t("Transmission status is stale.", '发送状态暂未更新。'));
    if (r && 'link_enabled' in r) lines.push(r.link_enabled ?
      t(`Minimum TX1 attenuation: ${r.min_attenuation_mdb / 1000} dB`, `链路最小 TX1 衰减：${r.min_attenuation_mdb / 1000} dB`) :
      t("The RF path is disabled. Transmission cannot start.", '链路尚未启用，不能发射。'));
    if (r?.run_id) {
      const tracking = r.mode === 'track';
      const span = r.continuous ? t('Continuous transmission', '持续发送') : t(`${r.duration_s} s`, `${r.duration_s} 秒`);
      const constellation = r.signal === 'b1i' ? t('BeiDou B1I', '北斗 B1I') : 'GPS L1 C/A';
      const scene = tracking ? t(`Route (${r.points} points)`, `轨迹 ${r.points} 点`) : t('Static point', '静态点');
      lines.push(`${t('Run ID: ', '运行编号：')}${r.run_id} · ${constellation} · ${scene} · ${span}`);
      if (tracking) lines.push(t(`Device time estimate: ${r.track_duration_s} s`, `板端预计总用时：${r.track_duration_s} 秒`));
      const ephemeris = {
        b1i_builtin: t('Built-in BeiDou ephemeris', '内置北斗星历'), uploaded: t('Upload', '上传档'),
        recent: t('Built-in GPS ephemeris', '内置 GPS 星历'),
      };
      const end = tracking ? ` → ${r.end_lat}°, ${r.end_lon}°` :
        t(` · Ellipsoid height ${r.height_m} m`, ` · 椭球高 ${r.height_m} m`);
      const attenuation = r.attenuation_mdb / 1000;
      const readback = r.attenuation_readback_mdb == null ? '—' : `${r.attenuation_readback_mdb / 1000} dB`;
      const confirmed = t('Confirmed', '已确认'), unconfirmed = t('Unconfirmed', '未确认');
      const cleanup = {confirmed, unconfirmed, not_started: t('Not started', '未执行'), pending: t('Pending', '等待')};
      lines.push(
        t('Ephemeris: ', '广播星历：') + (ephemeris[r.nav] || t('Historical GPS ephemeris', '历史 GPS 星历')),
        `${r.lat}°, ${r.lon}°${end}`,
        t(`TX1 attenuation: set ${attenuation} dB, readback ${readback}`, `TX1 衰减：设置 ${attenuation} dB，寄存器回读 ${readback}`),
        `${t('FPGA start: ', 'FPGA 启动：')}${r.armed ? confirmed : unconfirmed} · ${t('Shutdown cleanup: ', '停机清理：')}${cleanup[r.cleanup] || t('Unknown', '未知')}`);
    }
    if (r?.pending_attenuation_mdb != null) lines.push(t(
      `Waiting for TX1 attenuation readback at ${r.pending_attenuation_mdb / 1000} dB`,
      `等待回读 TX1 衰减 ${r.pending_attenuation_mdb / 1000} dB`));
    if (reason()[r?.reason]) lines.push(reason()[r.reason]);
    $('tx-report').textContent = lines.filter(Boolean).join('\n');
  }
  async function command(body, clock = false) {
    const control = new AbortController();
    const timeout = setTimeout(() => control.abort(), 4000);
    try {
      const response = await fetch(clock ? '/cgi-bin/tx?clock' : '/cgi-bin/tx', {cache: 'no-store', signal: control.signal,
        ...(body ? {method: 'POST', headers: {'Content-Type': 'application/vnd.e200.tx'}, body} : {})});
      return {ok: response.ok, data: await response.json()};
    } finally { clearTimeout(timeout); }
  }
  function updateSnapshot(data) {
    snapshot = data;
    if (active.includes(data.state) && data.signal) {
      signal.value = data.signal;
      if (data.signal === 'b1i' && data.run_id !== restoredB1i) {
        restoredB1i = data.run_id;
        b1iSource.value = data.nav === 'uploaded' ? 'upload' : 'builtin';
        if (data.mode !== 'track') {
          mode.value = 'static';
          inputs.lat.value = String(data.lat);
          inputs.lon.value = String(data.lon);
          inputs.height_m.value = String(data.height_m);
          sceneMap.render();
        }
      }
    }
    const trackId = data.mode === 'track' && active.includes(data.state) ? data.run_id : null;
    // Routes are immutable for a run. Refit only when first seeing it, never on each poll.
    if (trackId && trackId === restoredTrackId) return;
    if (trackId && sceneMap.showActiveTrack(data.waypoints, data.points)) restoredTrackId = trackId;
    else if (restoredTrackId) {
      restoredTrackId = null;
      sceneMap.unlockTrack();
    }
  }
  async function refresh() {
    if (working) return;
    const sequence = ++requestSequence;
    try {
      const {ok, data} = await command();
      if (sequence === requestSequence) {
        txAvailable = ok;
        if (ok) updateSnapshot(data);
        else if (!snapshot) snapshot = {state: 'unavailable'};
      }
    } catch {
      if (sequence === requestSequence) {
        txAvailable = false;
        if (!snapshot) snapshot = {state: 'unavailable'};
      }
    }
    render();
  }
  async function send(body) {
    if (working) return;
    working = true; ++requestSequence; error = null; render();
    try {
      const {ok, data} = await command(body);
      if (ok) updateSnapshot(data);
      else error = () => labels()[data.state] || t("Device rejected the request. Check the inputs.", '板端未接受请求，请检查输入。');
    } catch { error = () => t("No acknowledgment. Check the device status before retrying.", '请求回执未收到。不会自动重试，请以板端状态为准。'); }
    finally { working = false; render(); await refresh(); }
  }
  $('tx-start').onclick = () => {
    if (working || !canStart()) { render(); return; }
    const attenuation = inputs.attenuation_db, nav = $('tx-nav').value;
    if (!attenuation.reportValidity()) return;
    const mdb = Math.round(1000 * attenuation.valueAsNumber);
    if (snapshot?.link_enabled && mdb < snapshot.min_attenuation_mdb) { error = () => labels().below_link_floor; render(); return; }
    if (signal.value === 'b1i') {
      if ($('tx-start').disabled || b1iPreview?.result?.state !== 'ready') return;
      const source = b1iBuiltin() ? 'builtin' : 'auto';
      const revision = b1iPreview.result.revision;
      if (mode.value === 'track') {
        const track = sceneMap.readTrack();
        if (track && b1iPreview.key === b1iKey(b1iTrackKey(track)))
          send([`track-b1i-${source}`, mdb, revision, ...track.flat()].join(','));
        return;
      }
      const point = sceneMap.readStatic();
      if (point && b1iPreview.key === b1iKey(point.join(',')))
        send([`start-b1i-${source}`, ...point, mdb, revision].join(','));
    } else if (mode.value === 'track') {
      const track = sceneMap.readTrack();
      if (track) send(['track-cont', 'auto', mdb, ...track.flat(), nav].join(','));
    } else {
      const point = sceneMap.readStatic();
      if (point) send(['start-cont', ...point, mdb, nav].join(','));
    }
  };
  $('tx-atten').onclick = () => {
    const attenuation = inputs.attenuation_db;
    if ($('tx-atten').disabled || !attenuation.reportValidity()) return;
    const mdb = Math.round(1000 * attenuation.valueAsNumber);
    if (mdb < snapshot.min_attenuation_mdb) { error = () => labels().below_link_floor; render(); return; }
    send(`atten,${snapshot.run_id},${mdb}`);
  };
  $('tx-stop').onclick = () => { if (snapshot?.run_id) send(`stop,${snapshot.run_id}`); };
  const navUpload = $('nav-upload'), navReport = $('nav-report'), navSelect = $('tx-nav');
  let uploading = false, uploadedGps = null;
  function showUploaded(data, select) {
    let option = navSelect.querySelector('[value="uploaded"]');
    if (!option) {
      option = document.createElement('option');
      option.value = 'uploaded';
      navSelect.append(option);
    }
    uploadedGps = data;
    option.textContent = t(`Upload · GPS week ${data.gps_week} / ${data.gps_tow} s`,
      `上传档 · GPS 周 ${data.gps_week} / ${data.gps_tow} 秒`);
    if (select) navSelect.value = option.value;
  }
  async function upload(file) {
    if (!file || uploading) return;
    if (!file.size || file.size > 1048576) { showUploadNotice(navReport, () => t("Choose a nonempty file no larger than 1 MiB.", '文件须小于等于 1 MiB。')); return; }
    uploading = navUpload.disabled = true;
    showUploadNotice(navReport, () => t("Validating…", '校验中…'));
    try {
      const response = await fetch('/cgi-bin/nav', {method: 'POST', cache: 'no-store',
        headers: {'Content-Type': 'application/vnd.e200.rinex'}, body: file});
      const data = await response.json();
      if (!response.ok || data.state !== 'ready') {
        showUploadNotice(navReport, () => t("Upload rejected. Check the GPS RINEX 2.x navigation file.", '上传未生效。请检查 GPS RINEX 2.x 导航文件。')); return;
      }
      showUploaded(data, true);
      showUploadNotice(navReport, () => t("Validation passed. Available for the next run.", '校验通过，下次启动可用。'));
    } catch { showUploadNotice(navReport, () => t("No upload acknowledgment. Refresh to check status.", '未收到上传回执，请刷新查看。')); }
    finally { uploading = navUpload.disabled = false; navUpload.value = ''; }
  }
  navUpload.onchange = () => upload(navUpload.files[0]);
  $('nav-drop').ondragover = (event) => event.preventDefault();
  $('nav-drop').ondrop = (event) => { event.preventDefault(); upload(event.dataTransfer.files[0]); };
  fetch('/cgi-bin/nav', {cache: 'no-store'}).then((r) => r.json()).then((data) => {
    if (!uploading && data.state === 'ready') showUploaded(data, false);
  }).catch(() => {});
  const b1iUpload = $('b1i-upload'), b1iUploadStatus = $('b1i-upload-status');
  b1iSource.onchange = () => sceneMap.render();
  signal.onchange = () => { if (!signal.disabled) sceneMap.render(); };
  b1iUpload.onchange = async () => {
    const file = b1iUpload.files[0];
    if (!file || b1iUploading || $('b1i-nav-panel').disabled) return;
    if (!file.size || file.size > 1048576) { showUploadNotice(b1iUploadStatus, () => t("Choose a nonempty file no larger than 1 MiB.", '文件须小于等于 1 MiB。')); return; }
    ++b1iUploadVersion;
    b1iUploading = b1iUpload.disabled = true;
    showUploadNotice(b1iUploadStatus, () => t("Validating…", '校验中…'));
    render();
    try {
      const response = await fetch('/cgi-bin/nav?b1i', {method: 'POST', cache: 'no-store',
        headers: {'Content-Type': 'application/vnd.e200.rinex'}, body: file});
      const data = await response.json();
      if (!response.ok || data.state !== 'ready') {
        showUploadNotice(b1iUploadStatus, () => t("Upload rejected. Check BeiDou RINEX 3, BDSA/BDSB, and D1 ephemerides.", '上传未生效。请检查北斗 RINEX 3、BDSA/BDSB 和 D1 星历。'));
      } else {
        b1iReady = true;
        b1iAutoTime = data.auto_time === true;
        showUploadNotice(b1iUploadStatus, () => t("Uploaded file loaded.", '已加载上传档。'));
      }
    } catch { showUploadNotice(b1iUploadStatus, () => t("No upload acknowledgment. Refresh to check status.", '未收到上传回执，请刷新查看。')); }
    finally { b1iUploading = b1iUpload.disabled = false; b1iUpload.value = ''; render(); }
  };
  async function poll() { await refresh(); setTimeout(poll, 1000); }
  const sceneMap = mountE200SceneMap($, render);
  E200Language.onChange(() => {
    if (uploadedGps) showUploaded(uploadedGps, false);
    for (const [element, message] of uploadNotices) element.textContent = message();
    sceneMap.render();
  });
  sceneMap.render();
  fetch('/cgi-bin/nav?b1i', {cache: 'no-store'}).then((r) => r.json()).then((data) => {
    if (!b1iUploadVersion) {
      b1iReady = data.state === 'ready';
      b1iAutoTime = b1iReady && data.auto_time === true;
      showUploadNotice(b1iUploadStatus, () => b1iReady ? t("Uploaded file loaded.", '已加载上传档。') : t("No BeiDou ephemeris uploaded.", '未上传北斗星历。'));
      render();
    }
  }).catch(() => {});
  poll();
  pollClock();
})();
