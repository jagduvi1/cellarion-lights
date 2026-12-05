'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { createApp } = require('../server');
const { SseParser, paint, budgetScale } = require('../sim-device');

const TOKEN = 'cel_test';

async function start(t, opts = {}) {
  const dataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'lights-test-'));
  const app = createApp({ dataDir, token: TOKEN, quiet: true, ...opts });
  await new Promise((r) => app.server.listen(0, '127.0.0.1', r));
  const base = `http://127.0.0.1:${app.server.address().port}`;
  t.after(async () => { await app.close(); fs.rmSync(dataDir, { recursive: true, force: true }); });
  const call = async (method, route, body, token = null) => {
    const res = await fetch(base + route, {
      method,
      headers: { ...(token ? { Authorization: `Bearer ${token}` } : {}), ...(body ? { 'Content-Type': 'application/json' } : {}) },
      body: body ? JSON.stringify(body) : undefined,
    });
    return { status: res.status, body: await res.json() };
  };
  return { app, base, call, dataDir };
}

/** Open the device stream and collect its events. */
async function openStream(base, token = TOKEN) {
  const controller = new AbortController();
  const res = await fetch(`${base}/api/lights/stream`, { headers: { Authorization: `Bearer ${token}` }, signal: controller.signal });
  const events = [];
  const comments = [];
  let ended = false;
  const parser = new SseParser();
  parser.on('event', (event, data) => events.push({ event, data: JSON.parse(data) }));
  parser.on('comment', (c) => comments.push(c));
  const decoder = new TextDecoder();
  (async () => {
    try { for await (const chunk of res.body) parser.feed(decoder.decode(chunk, { stream: true })); } catch { /* aborted */ }
    ended = true;
  })();
  const until = async (check, what) => {
    for (let i = 0; i < 200; i++) { if (check()) return; await new Promise((r) => setTimeout(r, 10)); }
    throw new Error(`timed out waiting for ${what}`);
  };
  return { res, events, comments, until, close: () => controller.abort(), isEnded: () => ended };
}

const SNAKE = { rows: [
  { row: 1, ledFirst: 3, ledLast: 53 }, { row: 2, ledFirst: 117, ledLast: 67 },
  { row: 3, ledFirst: 131, ledLast: 181 }, { row: 4, ledFirst: 245, ledLast: 195 },
] };

test('the device routes need the token', async (t) => {
  const { call } = await start(t);
  assert.equal((await call('GET', '/api/lights/frame')).status, 401);
  assert.equal((await call('GET', '/api/lights/frame', null, 'cel_wrong')).status, 401);
  assert.equal((await call('GET', '/api/lights/stream', null, 'cel_wrong')).status, 401);
  assert.equal((await call('POST', '/api/lights/status', { firmware: 'x' })).status, 401);
  assert.equal((await call('GET', '/api/lights/frame', null, TOKEN)).status, 200);
});

test('a dark controller gets an empty frame', async (t) => {
  const { call } = await start(t);
  const { body } = await call('GET', '/api/lights/frame', null, TOKEN);
  assert.deepEqual(body.layers, []);
  assert.equal(body.ttl, 0);
});

test('the stream says hello, sends the current frame, then every change', async (t) => {
  const { base, call } = await start(t);
  const stream = await openStream(base);
  t.after(stream.close);
  assert.equal(stream.res.headers.get('content-type'), 'text/event-stream');
  await stream.until(() => stream.events.length >= 2, 'hello and the first frame');
  assert.equal(stream.events[0].event, 'hello');
  assert.equal(stream.events[0].data.protocol, 1);
  assert.deepEqual(stream.events[1].data.layers, []);

  await call('POST', '/dev/probe', { led: 57, color: 'FF0000' });
  await stream.until(() => stream.events.length >= 3, 'the probe frame');
  const frame = stream.events[2].data;
  assert.deepEqual(frame.layers, [{ color: 'FF0000', effect: 'steady', level: 60, leds: [[0, 57, 1]] }]);
  assert.equal(frame.ttl, 60);
  assert.ok(frame.rev > stream.events[1].data.rev);

  await call('POST', '/dev/off');
  await stream.until(() => stream.events.length >= 4, 'the dark frame');
  assert.deepEqual(stream.events[3].data.layers, []);
});

test('a second connection replaces the first', async (t) => {
  const { base, app } = await start(t);
  const first = await openStream(base);
  await first.until(() => first.events.length >= 2, 'the first hello');
  const second = await openStream(base);
  t.after(second.close);
  await second.until(() => second.events.length >= 2, 'the second hello');
  await first.until(() => first.isEnded(), 'the first stream to end');
  await second.until(() => app.state.disconnects === 1, 'the disconnect to be counted');
  assert.equal(app.state.connects, 2);
  assert.ok(app.state.stream, 'the second stream is the live one');
});

test('heartbeats arrive while nothing changes', async (t) => {
  const { base } = await start(t, { heartbeatMs: 30 });
  const stream = await openStream(base);
  t.after(stream.close);
  await stream.until(() => stream.comments.filter((c) => c === 'hb').length >= 2, 'two heartbeats');
});

test('the status report is kept and sets the strip length', async (t) => {
  const { call } = await start(t);
  const status = { protocol: 1, firmware: 'test-0.1', outputs: [{ leds: 120, kind: 'rgb' }], budgetMa: 500 };
  assert.deepEqual((await call('POST', '/api/lights/status', status, TOKEN)).body, { ok: true });
  const state = (await call('GET', '/dev/state')).body;
  assert.equal(state.status.firmware, 'test-0.1');
  assert.deepEqual(state.ledCounts, [120]);
  // A row past the end of the strip is now refused.
  const saved = await call('PUT', '/dev/map', SNAKE);
  assert.equal(saved.status, 400);
  assert.ok(saved.body.problems.some((p) => p.includes('120 LEDs')));
});

test('a map is saved, kept on disk, and dropped when the rack changes shape', async (t) => {
  const { call, app, dataDir } = await start(t);
  const onDisk = () => JSON.parse(fs.readFileSync(path.join(dataDir, 'state.json'), 'utf8'));
  assert.equal((await call('PUT', '/dev/map', SNAKE)).status, 200);
  assert.equal(app.state.map.runs.length, 4);
  assert.deepEqual(app.state.map.runs[1].places[0], [11]);
  assert.equal(onDisk().map.runs.length, 4);
  assert.equal(onDisk().token, TOKEN);
  await call('POST', '/dev/rack', { rows: 5, cols: 10 });
  assert.equal(app.state.map, null);
  assert.equal(onDisk().map, null);
});

test('suggest fills the rows from the marked ones', async (t) => {
  const { call } = await start(t);
  const { status, body } = await call('POST', '/dev/suggest', { marked: SNAKE.rows.slice(0, 2) });
  assert.equal(status, 200);
  assert.equal(body.alternates, true);
  assert.deepEqual(body.rows[3], { row: 4, ledFirst: 245, ledLast: 195, marked: false });
  assert.equal((await call('POST', '/dev/suggest', { marked: [] })).status, 400);
});

test('find a bottle on top of the rack view, and each ends by itself', async (t) => {
  const { call, app } = await start(t);
  await call('PUT', '/dev/map', SNAKE);
  const lens = await call('POST', '/dev/lens', { kind: 'maturity', ttl: 300 });
  assert.equal(lens.status, 200);
  assert.ok(lens.body.frame.layers.every((l) => l.effect === 'steady' && l.level === 25));
  assert.equal(lens.body.frame.ttl, 300);

  const find = await call('POST', '/dev/locate', { places: [2], ttl: 1 });
  const top = find.body.frame.layers.at(-1);
  assert.deepEqual(top, { color: '00FF40', effect: 'pulse', level: 100, leds: [[0, 8, 3]] });
  assert.equal(find.body.render.missing.length, 0);

  // The highlight runs out after a second; the rack view stays.
  await new Promise((r) => setTimeout(r, 1200));
  const after = app.currentFrame();
  assert.ok(after.layers.length > 0);
  assert.ok(after.layers.every((l) => l.effect === 'steady'));
  assert.ok(after.rev > find.body.frame.rev, 'a new frame was sent when the highlight ended');
});

test('a place that is not in the map is reported', async (t) => {
  const { call } = await start(t);
  await call('PUT', '/dev/map', { rows: SNAKE.rows.slice(0, 2) });
  const { body } = await call('POST', '/dev/locate', { places: [5, 35] });
  assert.deepEqual(body.render.missing, [35]);
  assert.equal(body.render.lit, 1);
});

test('the walk-through lights a place of a draft that is not saved', async (t) => {
  const { call, app } = await start(t);
  const { status, body } = await call('POST', '/dev/draft-place', { draft: SNAKE, place: 11 });
  assert.equal(status, 200);
  assert.deepEqual(body.leds, { output: 0, first: 116, count: 3, behind: false });
  assert.equal(app.state.map, null);
});

test('a typed frame is checked', async (t) => {
  const { call } = await start(t);
  const bad = await call('POST', '/dev/frame', { layers: [{ color: 'nope', leds: [] }] });
  assert.ok(bad.body.problems.length > 0);
});

test('the simulated controller paints layers in order and keeps the budget', () => {
  const strip = paint({ layers: [
    { color: '00FF00', level: 100, leds: [[0, 0, 4]] },
    { color: 'FF0000', effect: 'pulse', level: 50, leds: [[0, 2, 2], [1, 0, 5], [0, 8, 5]] },
  ] }, 10);
  assert.deepEqual(strip.map((p) => (p ? `${p.r ? 'R' : 'G'}${p.level}` : '.')).join(' '), 'G100 G100 R50 R50 . . . . R50 R50');
  assert.equal(strip[2].effect, 'pulse');

  // 10 LEDs: 10 mA dark. Lit: 2×20 + 4×10 = 80 mA. Budget 60: 10 dark, 76/255×20
  // for the signal LED, 6 lowest steps of 20/255: about 43.6 mA left for light.
  // Green (level 100) is at or above the top layer's level (50): one group.
  const fit = budgetScale(strip, 60);
  const room = 60 - 10 - (76 / 255) * 20 - 6 * (20 / 255);
  assert.ok(Math.abs(fit.scale - room / 80) < 1e-9);
  assert.ok(fit.estMa <= 60);
  assert.equal(budgetScale(strip, 500).scale, 1);
});

test('the simulated controller dims the layers under the top one first, like the firmware', () => {
  // A dim rack view on 8 LEDs, a bright found bottle on 2 of them.
  const strip = paint({ layers: [
    { color: 'FFFFFF', level: 20, leds: [[0, 0, 10]] },
    { color: '00FF00', effect: 'pulse', level: 100, leds: [[0, 4, 2]] },
  ] }, 10);
  // Light: 8 × 60 × 0.2 = 96 mA below the top, 2 × 20 = 40 mA on top.
  const fit = budgetScale(strip, 100);
  assert.equal(fit.upper, 1, 'the found bottle keeps its brightness');
  assert.ok(fit.lower < 1 && fit.lower >= 0.1);
  assert.ok(fit.estMa <= 100);
});

test('the test page answers only to this computer\'s own names and pages', async (t) => {
  const http = require('node:http');
  const { base } = await start(t);
  const port = new URL(base).port;
  const get = (headers) => new Promise((resolve, reject) => {
    const req = http.request({ host: '127.0.0.1', port, path: '/dev/state', headers }, (res) => { res.resume(); resolve(res.statusCode); });
    req.on('error', reject);
    req.end();
  });
  assert.equal(await get({ Host: `127.0.0.1:${port}` }), 200);
  assert.equal(await get({ Host: `localhost:${port}` }), 200);
  assert.equal(await get({ Host: `rebind.attacker.example:${port}` }), 403, 'DNS rebinding');
  assert.equal(await get({ Host: `127.0.0.1:${port}`, Origin: 'https://attacker.example' }), 403, 'another site');
  assert.equal(await get({ Host: `127.0.0.1:${port}`, Origin: `http://127.0.0.1:${port}` }), 200);
});

test('a rack imported from Cellarion: its size, its bottles, find by wine, the real rack view', async (t) => {
  const { call, app } = await start(t);
  await call('PUT', '/dev/map', SNAKE); // a map for the made-up 4 x 10 rack
  const imported = await call('POST', '/dev/import-rack', {
    rack: { id: 'r1', name: 'Rack A', rows: 2, cols: 10 },
    bottles: {
      3: { name: 'The Blend', producer: 'Gabrielskloof', vintage: '2023', type: 'red', maturity: 'early' },
      4: { name: 'The Blend', producer: 'Gabrielskloof', vintage: '2023', type: 'red', maturity: 'early' },
      12: { name: 'Riesling Tradition', producer: 'Kuhn', vintage: '2024', type: 'white', maturity: 'peak' },
      99: { name: 'Not in this rack', type: 'red' },
    },
  });
  assert.equal(imported.status, 200);
  assert.equal(imported.body.bottles, 3, 'a place the rack does not have is left out');
  assert.equal(app.state.map, null, 'another shape: the old map is dropped');
  assert.equal(app.state.rack.name, 'Rack A');

  await call('PUT', '/dev/map', { rows: SNAKE.rows.slice(0, 2) });
  const find = await call('POST', '/dev/locate', { wine: 'blend' });
  assert.equal(find.body.render.lit, 2);
  assert.deepEqual(find.body.frame.layers[0].leds, [[0, 13, 3], [0, 19, 3]]);

  const type = await call('POST', '/dev/lens', { kind: 'type' });
  assert.deepEqual(type.body.tones, { 3: 'red', 4: 'red', 12: 'white' });
  const window = await call('POST', '/dev/lens', { kind: 'maturity' });
  assert.deepEqual(window.body.tones, { 3: 'early', 4: 'early', 12: 'peak' });

  // A rack typed by hand is a made-up one again.
  await call('POST', '/dev/rack', { rows: 2, cols: 10 });
  assert.deepEqual(app.state.bottles, {});
});
