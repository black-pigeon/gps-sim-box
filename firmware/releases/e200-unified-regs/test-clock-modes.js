const {test} = require('node:test');
const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {runInNewContext} = require('node:vm');
const {join} = require('node:path');

test('manual DAC and both reference modes use their own readiness rules', async () => {
  const elements = new Map(), polls = [], posts = [];
  const idle = {state: 'idle', link_enabled: true, min_attenuation_mdb: 30000};
  const board = {fpga: 'verified', session: 'idle', resources: 'free'};
  const clock = {reference: '10mhz', valid: false, dac: null, dac_busy: false, mode: '10mhz'};
  let reply = {...idle, board: {...board, clock}};
  const dom = (id) => {
    if (!elements.has(id)) elements.set(id, {dataset: {}, addEventListener() {}, elements: {attenuation_db: {}}, reportValidity: () => true});
    return elements.get(id);
  };
  runInNewContext(readFileSync(join(process.env.E200_WEB_SOURCE, 'tx.js'), 'utf8'), {
    document: {getElementById: dom}, AbortController,
    fetch: async (url, opts) => {
      if (url.endsWith('/nav')) return {json: async () => ({state: 'empty'})};
      if (opts.body) {
        posts.push(opts.body);
        if (opts.body === 'clock,manual,46000') reply = {...idle, board: {...board, clock: {...clock, mode: 'manual', dac: 46000}}};
      }
      return {ok: true, json: async () => reply};
    },
    setTimeout: (f, ms) => { if (ms === 1000) polls.push(f); }, clearTimeout() {},
  });
  await new Promise(setImmediate);
  assert.equal(dom('tx-clock-controls').hidden, false);
  assert.equal(dom('tx-start').disabled, true);
  dom('tx-clock-mode').value = 'manual';
  dom('tx-clock-dac').valueAsNumber = 46000;
  dom('tx-clock-mode').onchange();
  await polls.shift()();
  assert.equal(dom('tx-clock-mode').value, 'manual', 'poll reset draft selection');
  await dom('tx-clock-apply').onclick();
  assert.deepEqual(posts, ['clock,manual,46000']);
  assert.equal(dom('tx-start').disabled, false, 'manual mode cannot require external reference');
  reply = {...idle, board: {...board, clock: {...clock, mode: 'pps', reference: 'pps', valid: true, dac: 45790}}};
  await polls.shift()();
  assert.equal(dom('tx-start').disabled, true, 'valid PPS does not by itself mean locked');
  reply.board.clock.locked = true;
  await polls.shift()();
  assert.equal(dom('tx-start').disabled, false);
  reply = {...reply, state: 'running', run_id: '0123456789abcdef'};
  await polls.shift()();
  assert.equal(dom('tx-clock-apply').disabled, true);
  assert.equal(dom('tx-stop').disabled, false);
});
