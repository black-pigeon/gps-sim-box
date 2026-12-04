'use strict';

function mountE200SceneMap($, onChange) {
  const inputs = $('scene').elements;
  const mode = $('tx-mode');
  const route = [];
  const maxPoints = 16;
  let trackLocked = false;
  const leaflet = globalThis.L;
  const map = leaflet?.map('scene-map', {minZoom: 2, maxZoom: 19, doubleClickZoom: false, attributionControl: true})
    .setView([34, 112], 4);
  const markers = leaflet?.layerGroup().addTo(map);
  const mapStatus = $('map-status');
  let tileFailed = false;
  if (map) {
    map.attributionControl?.setPrefix(false);
    leaflet.tileLayer('https://tile.openstreetmap.org/{z}/{x}/{y}.png', {
      maxNativeZoom: 19,
      attribution: '&copy; <a href="https://www.openstreetmap.org/copyright" target="_blank" rel="noopener">OpenStreetMap</a>',
    }).on('loading', () => { tileFailed = false; })
      .on('tileerror', () => {
        tileFailed = true;
        mapStatus.hidden = false;
        mapStatus.textContent = '街道底图暂不可用。仍可在网格上选点，或输入精确坐标。';
      }).on('load', () => { mapStatus.hidden = !tileFailed; }).addTo(map);
    leaflet.control?.scale({imperial: false}).addTo(map);
  } else {
    $('scene-map').hidden = true;
    mapStatus.hidden = false;
    mapStatus.textContent = '地图组件未加载。可通过坐标输入编辑场景。';
  }

  function validCoordinates() {
    return inputs.lat.value !== '' && inputs.lon.value !== '' &&
      Number.isFinite(inputs.lat.valueAsNumber) && Math.abs(inputs.lat.valueAsNumber) <= 90 &&
      Number.isFinite(inputs.lon.valueAsNumber) && Math.abs(inputs.lon.valueAsNumber) <= 180;
  }

  function readStatic(prompt = true) {
    const fields = [inputs.lat, inputs.lon, inputs.height_m];
    const height = inputs.height_m.valueAsNumber;
    if (!prompt && (!validCoordinates() || inputs.height_m.value === '' || !Number.isFinite(height) ||
        height < -500 || height > 100000)) return null;
    if (prompt && !fields.every((input) => input.reportValidity())) return null;
    return fields.map((input) => input.valueAsNumber);
  }

  function wrapLongitude(lon) { return lon >= -180 && lon <= 180 ? lon : ((lon + 180) % 360 + 360) % 360 - 180; }
  function displayPosition(lat, lon, reference) {
    return [Math.max(-85.05112878, Math.min(85.05112878, lat)), lon + 360 * Math.round((reference - lon) / 360)];
  }
  function selectedPosition({lat, lng}) { return [+lat.toFixed(7), +wrapLongitude(lng).toFixed(7)]; }
  function putStatic(latlng) {
    const [lat, lon] = selectedPosition(latlng);
    inputs.lat.value = String(lat);
    inputs.lon.value = String(lon);
    render();
  }

  // Use the same WGS-84 conversion and segment rules as static_scene.c and scene.c.
  function ecef([lat, lon, height]) {
    const phi = lat * Math.PI / 180, lambda = lon * Math.PI / 180;
    const eccentricitySquared = 6.6943799901413165e-3;
    const sin = Math.sin(phi);
    const n = 6378137 / Math.sqrt(1 - eccentricitySquared * sin * sin);
    return [(n + height) * Math.cos(phi) * Math.cos(lambda), (n + height) * Math.cos(phi) * Math.sin(lambda),
      (n * (1 - eccentricitySquared) + height) * sin];
  }

  function formatTime(seconds) {
    const hours = Math.floor(seconds / 3600), minutes = Math.floor(seconds / 60) % 60;
    return `${hours ? `${hours} 小时 ` : ''}${minutes ? `${minutes} 分 ` : ''}${seconds % 60} 秒`;
  }

  function preflight() {
    if (route.length < 2) return {ok: false, text: '请添加至少两个航点。'};
    let previous = ecef(route[0]);
    let travel = 0, total = 0;
    for (const point of route.slice(1)) {
      const position = ecef(point);
      const metres = Math.hypot(...position.map((value, i) => value - previous[i]));
      if (metres < .01) continue;
      // Match tx_plan_track, including the speed/acceleration margin and duplicate handling.
      travel += Math.ceil(Math.max(1, 1.875 * metres / 50, Math.sqrt(6 * metres / 12)));
      total += metres;
      previous = position;
    }
    if (!travel) return {ok: false, text: '航点都在同一位置，请移动至少一个航点。'};
    const distance = total >= 1000 ? `${(total / 1000).toFixed(2)} 公里` : `${total.toFixed(1)} 米`;
    return {ok: true, text: `全程 ${distance} · 实际移动 ${formatTime(travel)} · 预计总用时 ${formatTime(travel + 50)}`};
  }

  function trackPositions() {
    let reference = map.getCenter().lng;
    return route.map(([lat, lon]) => {
      const position = displayPosition(lat, lon, reference);
      reference = position[1];
      return position;
    });
  }

  function renderMap() {
    if (!map) return;
    markers.clearLayers();
    if (mode.value === 'track') {
      const points = trackPositions();
      if (points.length > 1) leaflet.polyline(points, {color: '#215a97', weight: 4, interactive: false}).addTo(markers);
      points.forEach((point, i) => {
        const icon = leaflet.divIcon({className: 'scene-pin', html: String(i + 1), iconSize: [28, 28], iconAnchor: [14, 14]});
        const marker = leaflet.marker(point, {icon, draggable: !trackLocked, title: `航点 ${i + 1}`}).addTo(markers);
        marker.on('dragend', () => {
          if (trackLocked) return;
          route[i] = [...selectedPosition(marker.getLatLng()), route[i][2]];
          render();
        });
      });
    } else if (validCoordinates()) {
      const position = displayPosition(inputs.lat.valueAsNumber, inputs.lon.valueAsNumber, map.getCenter().lng);
      const marker = leaflet.marker(position, {draggable: true, title: '静态点', alt: '静态点'}).addTo(markers);
      marker.on('dragend', () => putStatic(marker.getLatLng()));
    }
  }

  function renderSummary() {
    const result = preflight();
    $('track-summary').textContent = result.text;
    $('track-summary').dataset.valid = String(result.ok);
    onChange();
  }

  function render() {
    const isTrack = mode.value === 'track';
    $('track-panel').hidden = !isTrack;
    mode.disabled = inputs.lat.disabled = inputs.lon.disabled = inputs.height_m.disabled = trackLocked;
    $('map-hint').textContent = trackLocked ? '正在显示板端轨迹，停止发送后可编辑。' :
      isTrack ? '点击地图添加航点，可拖动图钉调整位置。' : '点击地图选择静态点，可拖动图钉微调坐标。';
    $('map-center').disabled = !map || (!validCoordinates() && !(isTrack && route.length));
    $('track-add').disabled = trackLocked || route.length >= maxPoints;
    $('track-undo').disabled = $('track-reset').disabled = trackLocked || !route.length;
    $('track-points').replaceChildren(...route.map(([lat, lon, height], i) => {
      const row = document.createElement('li'), coords = document.createElement('span'), remove = document.createElement('button');
      coords.textContent = `${lat.toFixed(7)}°, ${lon.toFixed(7)}° · ${height} m`;
      remove.type = 'button';
      remove.textContent = '删除';
      remove.setAttribute?.('aria-label', `删除航点 ${i + 1}`);
      remove.disabled = trackLocked;
      remove.onclick = () => { if (!trackLocked) { route.splice(i, 1); render(); } };
      row.append(coords, remove);
      return row;
    }));
    renderMap();
    renderSummary();
  }

  function add(point) {
    if (trackLocked || !point || route.length >= maxPoints) return;
    route.push(point);
    render();
  }

  map?.on('click', ({latlng}) => {
    if (trackLocked) return;
    if (mode.value !== 'track') { putStatic(latlng); return; }
    if (inputs.height_m.reportValidity()) add([...selectedPosition(latlng), inputs.height_m.valueAsNumber]);
  });
  map?.on('moveend', renderMap);
  mode.addEventListener('change', render);
  inputs.lat.addEventListener('input', render);
  inputs.lon.addEventListener('input', render);
  inputs.height_m.addEventListener('input', renderSummary);
  function fitTrack() {
    if (map) map.fitBounds(leaflet.latLngBounds(trackPositions()), {padding: [35, 35], maxZoom: 17});
  }
  $('map-center').onclick = () => {
    if (!map) return;
    if (mode.value === 'track' && route.length > 1) {
      fitTrack();
      return;
    }
    const point = mode.value === 'track' && route[0] ? route[0] :
      validCoordinates() ? [inputs.lat.valueAsNumber, inputs.lon.valueAsNumber] : null;
    if (point) map.setView(displayPosition(point[0], point[1], map.getCenter().lng), Math.max(16, map.getZoom()));
  };
  $('track-add').onclick = () => add(readStatic());
  $('track-undo').onclick = () => { if (!trackLocked) { route.pop(); render(); } };
  $('track-reset').onclick = () => { if (!trackLocked) { route.length = 0; render(); } };

  function showActiveTrack(waypoints, count) {
    if (!Array.isArray(waypoints) || waypoints.length !== count || count < 2 || count > maxPoints ||
        !waypoints.every(point => Array.isArray(point) && point.length === 3 && point.every(Number.isFinite) &&
          Math.abs(point[0]) <= 90 && Math.abs(point[1]) <= 180 && point[2] >= -500 && point[2] <= 100000)) return false;
    route.splice(0, route.length, ...waypoints.map(point => point.slice()));
    mode.value = 'track';
    trackLocked = true;
    render();
    fitTrack();
    return true;
  }

  function unlockTrack() { trackLocked = false; render(); }

  return {render, readStatic, showActiveTrack, unlockTrack, ready: () => mode.value !== 'track' || preflight().ok,
    readTrack: () => preflight().ok ? route : null};
}
