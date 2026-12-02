const { test } = require('node:test');
const assert = require('node:assert/strict');
const { readFileSync } = require('node:fs');
const { runInNewContext } = require('node:vm');
const { join } = require('node:path');

const script = readFileSync(join(__dirname, '../firmware/board/e200/gnss-web/production/tx.js'), 'utf8');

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
  runInNewContext(script, {
    document: {getElementById: element}, AbortController,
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

function sceneFixture(withLeaflet = true, board = {}) {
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
  const env = {
    document: {getElementById: element, createElement: () => element(Symbol())}, AbortController,
    fetch: async (path, options) => {
      if (path.endsWith('/nav')) return response({state: 'empty'});
      if (path.endsWith('?clock')) return response({state: 'unavailable'});
      if (options.method === 'POST') {
        commands.push(options.body);
        if (options.body.startsWith('stop,')) board.tx = {...board.tx, state: 'stopped'};
      }
      return response(board.tx || {state: 'idle', link_enabled: true, min_attenuation_mdb: 30000});
    },
    setTimeout: (callback, delay) => { if (delay === 1000) timers.push(callback); }, clearTimeout() {},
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
  runInNewContext(`${mapScript}\n${script}`, env);
  return {element, inputs, map, group, tiles, commands, timers, fits};
}

const flush = () => new Promise(setImmediate);
const mapClick = ({map}, lat, lng) => map.events.click({latlng: {lat, lng}});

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
