// Run with node --test; E200_WEB_SOURCE points to the patched Web12 source directory.
const {test} = require('node:test');
const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {runInNewContext} = require('node:vm');
const {join} = require('node:path');

test('start readiness follows live board status; stop stays available during a run', async () => {
  const elements = new Map();
  const handlers = [];
  let reply = {state: 'idle', link_enabled: true, min_attenuation_mdb: 30000};
  const validClock = {reference: '10mhz', valid: true, error_ppb: -25, dac: 45790, dac_busy: false};
  const dom = (id) => {
    if (!elements.has(id)) elements.set(id, {dataset: {}, addEventListener() {}, elements: {attenuation_db: {}}});
    return elements.get(id);
  };
  runInNewContext(readFileSync(join(process.env.E200_WEB_SOURCE, 'tx.js'), 'utf8'), {
    document: {getElementById: dom}, AbortController,
    fetch: async (url) => {
      if (url.endsWith('/nav')) return {json: async () => ({state: 'empty'})};
      if (!reply) throw Error('board disconnected');
      return {ok: true, json: async () => reply};
    },
    setTimeout: (fn, ms) => { if (ms === 1000) handlers.push(fn); }, clearTimeout() {},
  });
  await new Promise(setImmediate);
  const update = async (next) => { reply = next; await handlers.shift()(); };
  const idle = reply;
  const board = {clock: validClock, fpga: 'verified', session: 'idle', resources: 'free'};
  assert.equal(dom('tx-start').disabled, true, 'old API must not show readiness');
  await update({...idle, board: {...board, clock: {...validClock, dac: null}}});
  assert.match(dom('tx-board-summary').textContent, /DAC 未初始化/);
  assert.equal(dom('tx-start').disabled, true);
  await update({...idle, board: {...board, clock: {...validClock, valid: false, error_ppb: null}}});
  assert.match(dom('tx-board-summary').textContent, /外部参考无效/);
  await update({...idle, board});
  assert.equal(dom('tx-start').disabled, false);
  assert.match(dom('tx-board-reference').textContent, /-25 ppb/);
  await update({...idle, board: {...board, resources: 'busy'}});
  assert.match(dom('tx-board-summary').textContent, /射频资源被占用/);
  await update({...idle, board, state: 'running', run_id: 'abcd', continuous: true});
  assert.equal(dom('tx-start').disabled, true);
  assert.equal(dom('tx-stop').disabled, false);
  await update(null);
  assert.equal(dom('tx-start').disabled, true);
  assert.equal(dom('tx-board-reference').textContent, '—');
  assert.match(dom('tx-board-summary').textContent, /不可用/);
});
