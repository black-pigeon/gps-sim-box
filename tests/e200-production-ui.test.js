const { test } = require('node:test');
const assert = require('node:assert/strict');
const { readFileSync } = require('node:fs');
const { runInNewContext } = require('node:vm');
const { join } = require('node:path');

const production = join(__dirname, '../firmware/board/e200/gnss-web/production');
const script = readFileSync(join(production, 'tx.js'), 'utf8');
const i18n = readFileSync(join(production, 'i18n.js'), 'utf8');

test('unlocked, missing, and stalled clock status is advisory while starting and stopping', async () => {
  const elements = new Map(), commands = [], timers = [];
  const input = (value) => ({ valueAsNumber: value, reportValidity: () => true });
  function element(id) {
    if (!elements.has(id)) elements.set(id, {dataset: {}, addEventListener() {}, elements: {
      lat: input(31), lon: input(121), height_m: input(0), attenuation_db: input(65),
    }});
    return elements.get(id);
  }
  element('tx-mode').value = 'static';
  element('tx-nav').value = 'legacy';
  const runId = '0123456789abcdef';
  let tx = {state: 'idle', link_enabled: true, min_attenuation_mdb: 30000};
  let clock = {mode: '10mhz', reference: '10mhz', valid: false, locked: false, dac: null};
  const response = (data) => ({ok: true, json: async () => data});
  runInNewContext(`${i18n}
${script}`, {
    document: {getElementById: element, documentElement: {}, querySelectorAll: () => []}, AbortController,
    localStorage: {getItem: () => 'zh-CN'},
    mountE200SceneMap: () => ({render() {}, ready: () => true, readStatic: () => [31, 121, 0]}),
    fetch: async (path, options) => {
      if (path.endsWith('/nav')) return response({state: 'empty'});
      if (path.endsWith('?clock')) return clock === null ? new Promise(() => {}) : response({state: 'available', clock});
      if (options.body) {
        commands.push(options.body);
        tx = {...tx, run_id: runId, state: options.body.startsWith('stop,') ? 'stopped' : 'running'};
      }
      return response(tx);
    },
    setTimeout: (callback, delay) => { if (delay < 4000) timers.push({callback, delay}); },
    clearTimeout() {},
  });
  const flush = () => new Promise(setImmediate);
  await flush();
  assert.match(element('tx-clock-report').textContent, /参考|未锁定/);
  assert.equal(element('tx-start').disabled, false);
  element('tx-start').onclick();
  await flush();
  assert.equal(element('tx-stop').disabled, false);
  clock = null;
  const clockPoll = timers.find(({delay}) => delay === 2000);
  assert.ok(clockPoll, 'clock has an independent poll');
  clockPoll.callback();
  await flush();
  assert.equal(element('tx-stop').disabled, false);
  element('tx-stop').onclick();
  await flush();
  assert.deepEqual(commands, ['start-cont,31,121,0,65000,legacy', `stop,${runId}`]);
  assert.equal(element('tx-start').disabled, false);
});

function sceneFixture(withLeaflet = true, board = {}, settings = {language: 'zh-CN'}) {
  const elements = new Map();
  const element = (id) => {
    if (!elements.has(id)) elements.set(id, {value: '', children: [], handlers: {},
      addEventListener(name, fn) { this.handlers[name] = fn; },
      replaceChildren(...children) { this.children = children; },
      append(...children) { this.children.push(...children); },
      setAttribute() {}, dataset: {},
      reportValidity() { return this.value !== '' && Number.isFinite(this.valueAsNumber); },
      get valueAsNumber() { return Number(this.value); },
      set valueAsNumber(n) { this.value = String(n); },
    });
    return elements.get(id);
  };
  const inputs = Object.fromEntries(['lat', 'lon', 'height_m', 'attenuation_db'].map((id) => [id, element(id)]));
  element('scene').elements = inputs;
  inputs.height_m.value = '20';
  inputs.attenuation_db.value = '65';
  element('tx-mode').value = 'static';
  element('tx-nav').value = 'recent';
  const commands = [], timers = [], fits = [];
  const map = {
    events: {}, on(event, fn) { this.events[event] = fn; return this; },
    getCenter: () => ({lat: 30, lng: 145}), setView() { return this; },
    getZoom: () => 4, fitBounds(points) { fits.push(points); },
  };
  const group = {layers: [], addTo() { return this; }, clearLayers() { this.layers = []; }};
  const tiles = {events: {}, on(event, fn) { this.events[event] = fn; return this; }, addTo() { return this; }};
  const response = (data) => ({ok: true, json: async () => data});
  const doc = {getElementById: element, createElement: () => element(Symbol()), documentElement: {lang: 'en'},
    querySelectorAll: () => []};
  const env = {
    document: doc, AbortController,
    localStorage: {getItem: () => settings.language, setItem: (_, value) => { settings.language = value; }},
    fetch: async (path, options) => {
      if (path.endsWith('/nav')) return response({state: 'empty'});
      if (path.endsWith('/nav?b1i')) return response({state: board.b1iReady ? 'ready' : 'empty', auto_time: board.autoTime});
      if (path.includes('/nav?b1i,')) return response(board.preview || {track_duration_s: 372, state: 'ready', bdt_week: 1090, bdt_sow: 335400.5, channels: 8, revision: '0123456789abcdef0123456789abcdef'});
      if (path.endsWith('?clock')) return response({state: 'unavailable'});
      if (options.method === 'POST') {
        commands.push(options.body);
        if (options.body.startsWith('stop,')) board.tx = {...board.tx, state: 'stopped'};
      }
      return response(board.tx || {state: 'idle', link_enabled: true, min_attenuation_mdb: 30000});
    },
    setTimeout: (callback, delay) => { if (delay === 1000) timers.push(callback); else if (delay === 250) setImmediate(callback); }, clearTimeout() {},
  };
  if (withLeaflet) env.L = {
    map: () => map, tileLayer: () => tiles, layerGroup: () => group,
    latLngBounds: (points) => points,
    divIcon: (opts) => opts,
    marker: (point, opts) => ({point, opts, events: {},
      on(event, fn) { this.events[event] = fn; return this; },
      addTo(parent) { parent.layers.push(this); return this; },
      getLatLng() { return {lat: this.point[0], lng: this.point[1]}; }}),
    polyline: (points) => ({points, addTo(parent) { parent.layers.push(this); return this; }}),
  };
  const folder = join(__dirname, '../firmware/board/e200/gnss-web/production');
  const mapScript = readFileSync(join(folder, 'scene-map.js'), 'utf8');
  runInNewContext(`${i18n}\n${mapScript}\n${script}`, env);
  return {element, inputs, map, group, tiles, commands, timers, fits, doc, settings};
}

const flush = () => new Promise(setImmediate);
const mapClick = ({map}, lat, lng) => map.events.click({latlng: {lat, lng}});

test('B1I defaults to built-in navigation and requires a successful static preview', async () => {
  const fixture = sceneFixture();
  const {element, commands} = fixture;
  await flush();
  element('tx-signal').value = 'b1i';
  element('tx-signal').onchange();
  assert.equal(element('tx-mode').disabled, false);
  mapClick(fixture, 31, 121);
  assert.equal(element('tx-start').disabled, true);
  element('tx-start').onclick();
  assert.deepEqual(commands, []);
  await flush();
  element('tx-start').onclick();
  await flush();
  assert.deepEqual(commands, ['start-b1i-builtin,31,121,20,65000,0123456789abcdef0123456789abcdef']);
});

test('switching B1I sources invalidates the previous preview, even for the same point', async () => {
  const fixture = sceneFixture(true, {b1iReady: true, autoTime: true});
  const {element, commands} = fixture;
  await flush();
  element('tx-signal').value = 'b1i';
  element('tx-signal').onchange();
  mapClick(fixture, 31, 121);
  await flush();
  assert.equal(element('tx-start').disabled, false);
  element('b1i-source').value = 'upload';
  element('b1i-source').onchange();
  assert.equal(element('tx-start').disabled, true);
  element('tx-start').onclick();
  assert.deepEqual(commands, []);
  await flush();
  element('tx-start').onclick();
  await flush();
  assert.deepEqual(commands, ['start-b1i-auto,31,121,20,65000,0123456789abcdef0123456789abcdef']);
});

test('refreshing a running B1I session restores its selected mode and location without restarting', async () => {
  const board = {tx: {state: 'running', mode: 'static', signal: 'b1i', lat: 31, lon: 121,
    height_m: 20, run_id: '0123456789abcdef', link_enabled: true}};
  const {element, inputs, commands} = sceneFixture(true, board);
  await flush();
  assert.equal(element('tx-signal').value, 'b1i');
  assert.equal(element('tx-signal').disabled, true);
  assert.equal(element('tx-start').disabled, true);
  assert.equal(inputs.lat.valueAsNumber, 31);
  assert.match(element('tx-report').textContent, /北斗 B1I/);
  assert.deepEqual(commands, []);
  element('tx-stop').onclick();
  await flush();
  assert.deepEqual(commands, ['stop,0123456789abcdef']);
  assert.equal(element('tx-signal').disabled, false);
});

test('B1I auto route checks every waypoint before allowing explicit start', async () => {
  const fixture = sceneFixture();
  const {element, commands} = fixture;
  await flush();
  element('tx-signal').value = 'b1i';
  element('tx-signal').onchange();
  assert.equal(element('tx-mode').disabled, false);
  element('tx-mode').value = 'track';
  element('tx-mode').handlers.change();
  mapClick(fixture, 31.2304, 121.4737);
  mapClick(fixture, 31.2304, 121.5637);
  assert.equal(element('tx-start').disabled, true);
  await flush();
  assert.match(element('b1i-report').textContent, /372 秒/);
  element('tx-start').onclick();
  await flush();
  assert.deepEqual(commands, ['track-b1i-builtin,65000,0123456789abcdef0123456789abcdef,31.2304,121.4737,20,31.2304,121.5637,20']);
  mapClick(fixture, 31.2304, 121.564);
  assert.equal(element('tx-start').disabled, true);
});

test('B1I route coverage failure explains where and cannot start', async () => {
  const fixture = sceneFixture(true, {b1iReady: true, autoTime: true,
    preview: {state: 'b1i_coverage', coverage_s: 135}});
  const {element, commands} = fixture;
  await flush();
  element('tx-signal').value = 'b1i';
  element('tx-signal').onchange();
  element('b1i-source').value = 'upload';
  element('b1i-source').onchange();
  element('tx-mode').value = 'track';
  element('tx-mode').handlers.change();
  mapClick(fixture, 31.2304, 121.4737);
  mapClick(fixture, 31.2304, 121.5637);
  await flush();
  assert.match(element('b1i-report').textContent, /135 秒/);
  assert.equal(element('tx-start').disabled, true);
  element('tx-start').onclick();
  assert.deepEqual(commands, []);
});

test('refresh restores a running B1I route from board status', async () => {
  const waypoints = [[31.2304, 121.4737, 20], [31.2304, 121.5637, 25]];
  const board = {tx: {state: 'running', mode: 'track', signal: 'b1i', nav: 'uploaded', points: 2, waypoints,
    run_id: '1234567890abcdef', continuous: true, link_enabled: true, min_attenuation_mdb: 30000}};
  const {element, fits, commands} = sceneFixture(true, board);
  await flush();
  assert.equal(element('tx-signal').value, 'b1i');
  assert.equal(element('tx-mode').value, 'track');
  assert.equal(element('b1i-source').value, 'upload');
  assert.equal(element('track-points').children.length, 2);
  assert.equal(fits.length, 1);
  assert.equal(element('tx-stop').disabled, false);
  assert.deepEqual(commands, []);
});

test('map click and marker drag set a single static location, with an explicit start', async () => {
  const fixture = sceneFixture(), {element, inputs, group, commands} = fixture;
  mapClick(fixture, 30.123456789, 145.2);
  assert.equal(inputs.lat.valueAsNumber, 30.1234568);
  assert.equal(group.layers.length, 1);
  const marker = group.layers[0];
  marker.point = [30.5, 145.5];
  marker.events.dragend();
  assert.deepEqual([inputs.lat.valueAsNumber, inputs.lon.valueAsNumber, inputs.height_m.valueAsNumber], [30.5, 145.5, 20]);
  assert.deepEqual(commands, []);
  await flush();
  element('tx-start').onclick();
  await flush();
  assert.deepEqual(commands, ['start-cont,30.5,145.5,20,65000,recent']);
});

test('track timing is automatic for the reported 9 km route, including a duplicate', async () => {
  const fixture = sceneFixture(), {element, group, commands, tiles} = fixture;
  element('tx-mode').value = 'track';
  element('tx-mode').handlers.change();
  tiles.events.tileerror();
  assert.equal(element('map-status').hidden, false);
  const route = [[30.8228226, 121.0071971], [30.8269535, 121.0659061],
    [30.8151606, 121.0638461], [30.8107341, 121.0422164]];
  for (const point of [...route.slice(0, 2), route[1], ...route.slice(2)]) mapClick(fixture, ...point);
  assert.match(element('track-summary').textContent, /9\.09 公里/);
  assert.match(element('track-summary').textContent, /预计总用时 6 分 32 秒/);
  await flush();
  assert.equal(element('tx-start').disabled, false);
  const last = group.layers.filter(({opts}) => opts).at(-1);
  last.point = [30.813, 121.044];
  last.events.dragend();
  assert.match(element('track-points').children.at(-1).children[0].textContent, /30\.813/);
  assert.doesNotMatch(element('track-summary').textContent, /6 分 32 秒/);
  assert.deepEqual(commands, []);
  element('tx-start').onclick();
  await flush();
  assert.deepEqual(commands, ['track-cont,auto,65000,30.8228226,121.0071971,20,30.8269535,121.0659061,20,30.8269535,121.0659061,20,30.8151606,121.0638461,20,30.813,121.044,20,recent']);
});

test('manually entered coordinates can build a route without Leaflet', () => {
  const {element, inputs} = sceneFixture(false);
  element('tx-mode').value = 'track';
  element('tx-mode').handlers.change();
  assert.equal(element('map-status').hidden, false);
  for (const lon of [145, 145.001]) {
    inputs.lat.value = '30';
    inputs.lon.value = String(lon);
    element('track-add').onclick();
  }
  assert.equal(element('track-points').children.length, 2);
  assert.match(element('track-summary').textContent, /实际移动 7 秒/);
});


test('a refreshed page restores the board’s running route without starting another run', async () => {
  const waypoints = [[30.8228226, 121.0071971, 120], [30.8269535, 121.0659061, 132.5],
    [30.8269535, 121.0659061, 132.5], [30.8107341, 121.0422164, -10]];
  const runId = '1234567890abcdef';
  const board = {tx: {state: 'running', mode: 'track', points: waypoints.length, waypoints, run_id: runId,
    continuous: true, link_enabled: true, min_attenuation_mdb: 30000}};
  // Each fresh browser context has an empty client-side draft and no previous start request.
  const firstPage = sceneFixture(true, board), refreshed = sceneFixture(true, board);
  await flush();
  const {element, group, commands, timers, fits} = refreshed;
  const list = element('track-points');
  const rowText = (point) => `${point[0].toFixed(7)}°, ${point[1].toFixed(7)}° · ${point[2]} m`;
  for (const page of [firstPage, refreshed]) {
    assert.equal(page.element('tx-mode').value, 'track');
    assert.deepEqual(page.element('track-points').children.map(row => row.children[0].textContent), waypoints.map(rowText));
    assert.match(page.element('tx-report').textContent, /1234567890abcdef/);
    assert.deepEqual(page.commands, []);
  }
  assert.equal(element('track-panel').hidden, false);
  assert.equal(element('tx-start').disabled, true);
  assert.equal(element('tx-stop').disabled, false);
  const points = waypoints.map(point => point.slice(0, 2));
  assert.deepEqual(JSON.parse(JSON.stringify(group.layers[0].points)), points);
  assert.deepEqual(JSON.parse(JSON.stringify(fits)), [points]);
  assert.equal(group.layers.length, waypoints.length + 1);
  assert.ok(group.layers.slice(1).every(marker => !marker.opts.draggable));
  assert.equal(element('tx-mode').disabled, true);
  assert.equal(list.children[1].children[1].disabled, true);
  mapClick(refreshed, 31, 122);
  assert.equal(list.children.length, waypoints.length);
  await timers.shift()();
  assert.equal(fits.length, 1, 'the same run does not refit the map on each poll');
  assert.deepEqual(commands, []);

  element('tx-stop').onclick();
  await flush();
  assert.deepEqual(commands, [`stop,${runId}`]);
  assert.equal(element('tx-stop').disabled, true);
  assert.equal(element('tx-mode').disabled, false);
  assert.equal(list.children.length, waypoints.length, 'the stopped route remains available to edit');
  list.children[1].children[1].onclick();
  await timers.shift()();
  assert.equal(list.children.length, waypoints.length - 1, 'idle polling does not overwrite edits');
});

test('an older status without waypoints does not invent a route or disable stop', async () => {
  const board = {tx: {state: 'running', mode: 'track', points: 3, run_id: '0123456789abcdef',
    continuous: true, link_enabled: true, min_attenuation_mdb: 30000}};
  const {element, commands, timers} = sceneFixture(false, board);
  await flush();
  assert.equal(element('tx-stop').disabled, false);
  assert.equal(element('track-points').children.length, 0);
  assert.deepEqual(commands, []);
  // A complete subsequent status (even for the same ID) restores the route without Leaflet.
  board.tx = {...board.tx, waypoints: [[30, 121, 0], [30.005, 121, 10], [30.009, 121, 0]]};
  await timers.shift()();
  assert.equal(element('track-points').children.length, 3);
});

test('language switch updates a restored running route in place and saves the choice', async () => {
  const board = {tx: {state: 'running', mode: 'track', signal: 'gps', continuous: true,
    points: 2, waypoints: [[31, 121, 20], [31, 121.01, 20]], track_duration_s: 92,
    run_id: '0123456789abcdef', link_enabled: true}};
  const page = sceneFixture(true, board, {language: null});
  await flush();
  assert.equal(page.doc.documentElement.lang, 'en');
  assert.match(page.element('tx-report').textContent, /FPGA confirmed transmission/);
  assert.match(page.element('map-hint').textContent, /Stop transmission to edit/);
  const language = page.element('ui-language');
  language.value = 'zh-CN';
  language.onchange();
  assert.equal(page.doc.documentElement.lang, 'zh-CN');
  assert.match(page.element('tx-report').textContent, /FPGA 已确认开始发送/);
  assert.match(page.element('map-hint').textContent, /停止发送后可编辑/);
  assert.equal(page.element('track-points').children.length, 2);
  assert.equal(page.element('tx-stop').disabled, false);
  assert.equal(page.fits.length, 1);
  assert.deepEqual(page.commands, []);
  assert.equal(page.settings.language, 'zh-CN');
  const reloaded = sceneFixture(true, board, page.settings);
  await flush();
  assert.equal(reloaded.doc.documentElement.lang, 'zh-CN');
  assert.match(reloaded.element('tx-report').textContent, /FPGA 已确认开始发送/);
});
