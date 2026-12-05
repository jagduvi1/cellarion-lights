'use strict';

/**
 * Stand-in server for testing a Cellarion light controller.
 *
 * THROW-AWAY. It speaks the device side of the design note (section 3) —
 * GET /api/lights/stream, GET /api/lights/frame, POST /api/lights/status —
 * so the hardware can be tested before Cellarion has those routes. It also
 * serves a test page (loopback only) to type frames, move one LED along the
 * strip, mark rows and try the mapping.
 *
 * One controller, one rack, a plain grid. No accounts, no database: the
 * token, the rack and the map are kept in data/state.json.
 */

const http = require('node:http');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const crypto = require('node:crypto');
const mapping = require('./mapping');
const frames = require('./frames');

const HEARTBEAT_MS = 25 * 1000;
const MAX_BODY = 64 * 1024;
const LOOPBACK = new Set(['127.0.0.1', '::1', '::ffff:127.0.0.1']);
const LOOPBACK_NAMES = new Set(['localhost', '127.0.0.1', '::1']);

/** The name in a Host header, without its port and brackets, lower case. */
function hostName(host) {
  const h = String(host || '').toLowerCase();
  if (h.startsWith('[')) {
    const end = h.indexOf(']');
    return end === -1 ? '' : h.slice(1, end);
  }
  const colon = h.lastIndexOf(':');
  return colon === -1 ? h : h.slice(0, colon);
}

/**
 * Whether a request to the test page may be served: it names this computer
 * (localhost, or one of its own addresses) and, when it says where it comes
 * from, comes from that same page. A web site that points a name of its own
 * at this computer (DNS rebinding) sends that name as Host, and a page of
 * another site that posts here sends its own Origin: both are turned away.
 * The device routes need the token instead.
 */
function pageRequestAllowed(req) {
  const host = req.headers.host;
  const name = hostName(host);
  const own = Object.values(os.networkInterfaces()).flat().filter(Boolean).map((i) => i.address.toLowerCase());
  if (!name || !(LOOPBACK_NAMES.has(name) || own.includes(name))) return false;
  const origin = req.headers.origin;
  return origin === undefined || origin.toLowerCase() === `http://${String(host).toLowerCase()}`;
}
const TONE_SETS = {
  maturity: ['not-ready', 'early', 'peak', 'peak', 'late', 'declining', 'none'],
  type: ['red', 'red', 'red', 'white', 'white', 'rosé', 'sparkling', 'dessert', 'fortified'],
};

function createApp({ dataDir, token = null, heartbeatMs = HEARTBEAT_MS, quiet = false, lan = false } = {}) {
  fs.mkdirSync(dataDir, { recursive: true });
  const stateFile = path.join(dataDir, 'state.json');
  const streamLog = path.join(dataDir, 'stream-log.jsonl');

  let saved = {};
  try { saved = JSON.parse(fs.readFileSync(stateFile, 'utf8')); } catch { /* first start */ }

  const state = {
    token: token || saved.token || `cel_${crypto.randomBytes(32).toString('hex')}`,
    rack: saved.rack || { rows: 4, cols: 10 },
    map: saved.map || null,
    bottles: saved.bottles || {},  // place -> { name, producer, vintage, type, maturity }, from Cellarion
    zones: saved.zones || [],
    assumedLeds: saved.assumedLeds || 300,
    tune: saved.tune || null,
    controller: { id: 'test-controller', name: 'Test rack' },
    status: null,
    statusAt: null,
    stream: null,
    connectedAt: null,
    connects: 0,
    disconnects: 0,
    rev: 0,
    raw: null,                             // { layers, until }: a hand-made frame, wins over the scene
    scene: { base: null, highlight: null }, // each { …, until }
    lastRender: { lit: 0, missing: [], truncated: false },
    log: [],
  };
  let timer = null;

  const persist = () => fs.writeFileSync(stateFile, JSON.stringify({
    token: state.token, rack: state.rack, map: state.map, assumedLeds: state.assumedLeds, tune: state.tune,
    bottles: state.bottles, zones: state.zones,
  }, null, 2));
  persist();

  const note = (text) => {
    state.log.push({ at: new Date().toISOString(), text });
    if (state.log.length > 80) state.log.shift();
    if (!quiet) console.log(`${new Date().toISOString().slice(11, 19)}  ${text}`);
  };
  const streamEvent = (event, extra = {}) => {
    fs.appendFileSync(streamLog, `${JSON.stringify({ at: new Date().toISOString(), event, ...extra })}\n`);
  };

  const ledCounts = () => {
    const outputs = state.status && Array.isArray(state.status.outputs) ? state.status.outputs : null;
    return outputs && outputs.length ? outputs.map((o) => o.leds) : [state.assumedLeds];
  };

  /** Drop what has run out, and say what the controller must show now. */
  function currentFrame(now = Date.now()) {
    if (state.raw && state.raw.until <= now) state.raw = null;
    for (const key of ['base', 'highlight']) {
      if (state.scene[key] && state.scene[key].until <= now) state.scene[key] = null;
    }
    let layers = [];
    let until = 0;
    if (state.raw) {
      layers = state.raw.layers;
      until = state.raw.until;
      state.lastRender = { lit: 0, missing: [], truncated: false };
    } else if (state.map && (state.scene.base || state.scene.highlight)) {
      const rendered = frames.renderLayers(state.map, state.scene, ledCounts());
      layers = rendered.layers;
      state.lastRender = { lit: rendered.lit, missing: rendered.missing, truncated: rendered.truncated };
      until = Math.max(state.scene.base ? state.scene.base.until : 0, state.scene.highlight ? state.scene.highlight.until : 0);
    }
    const frame = { rev: state.rev, ttl: layers.length ? Math.max(1, Math.ceil((until - now) / 1000)) : 0, layers };
    if (state.tune) frame.tune = state.tune; // test only: lets the page change pulse and blink without a new firmware
    return frame;
  }

  /** The time of the next change that happens by itself. */
  function nextExpiry() {
    const times = [state.raw, state.scene.base, state.scene.highlight].filter(Boolean).map((p) => p.until);
    return times.length ? Math.min(...times) : null;
  }

  /** Something changed: send the new frame and wait for the next expiry. */
  function push(reason) {
    state.rev += 1;
    const frame = currentFrame();
    if (state.stream) state.stream.write(`event: frame\ndata: ${JSON.stringify(frame)}\n\n`);
    note(`frame ${frame.rev} (${reason}): ${frame.layers.length} layer(s), ttl ${frame.ttl}s${state.stream ? '' : ' — no controller connected'}`);
    clearTimeout(timer);
    const next = nextExpiry();
    if (next !== null) timer = setTimeout(() => push('time ran out'), Math.max(50, next - Date.now() + 20));
    return frame;
  }

  const seconds = (value, fallback, max = frames.LIMITS.ttl) => {
    const n = Number(value);
    return Number.isFinite(n) && n > 0 ? Math.min(max, Math.round(n)) : fallback;
  };

  function setRaw(layers, ttl, reason) {
    const problems = frames.validateFrame({ layers });
    if (problems.length) return { problems };
    state.raw = { layers, until: Date.now() + seconds(ttl, 60) * 1000 };
    return { frame: push(reason) };
  }

  /** The stand-in's rack is a plain grid: one run for each row. */
  function buildMap({ rows, fill, nudges, output = 0 }) {
    return {
      runs: rows.map((r) => ({ output, ledFirst: r.ledFirst, ledLast: r.ledLast, places: mapping.gridPlaces(r.row, state.rack.cols) })),
      fill: fill === undefined ? mapping.DEFAULT_FILL : fill,
      nudges: nudges || [],
    };
  }
  const checkMap = (map) => mapping.validateMap(map, { ledCounts: ledCounts(), maxPlace: state.rack.rows * state.rack.cols });

  // ── HTTP plumbing ────────────────────────────────────────────────────
  const send = (res, code, body) => {
    const text = JSON.stringify(body);
    res.writeHead(code, { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(text), 'Cache-Control': 'no-store' });
    res.end(text);
  };
  const readJson = (req) => new Promise((resolve, reject) => {
    let size = 0; const chunks = [];
    req.on('data', (c) => { size += c.length; if (size > MAX_BODY) { reject(new Error('Body too large')); req.destroy(); } else chunks.push(c); });
    req.on('end', () => { try { resolve(chunks.length ? JSON.parse(Buffer.concat(chunks).toString('utf8')) : {}); } catch { reject(new Error('Not JSON')); } });
    req.on('error', reject);
  });
  const authorised = (req) => {
    const given = Buffer.from(String(req.headers.authorization || ''));
    const wanted = Buffer.from(`Bearer ${state.token}`);
    return given.length === wanted.length && crypto.timingSafeEqual(given, wanted);
  };

  // ── Device routes (the protocol) ─────────────────────────────────────
  function deviceStream(req, res) {
    if (state.stream) { // one stream for a controller: the new one replaces the old
      note('a new connection replaces the old one');
      state.stream.end();
    }
    res.writeHead(200, {
      'Content-Type': 'text/event-stream',
      'Cache-Control': 'no-cache, no-transform',
      'X-Accel-Buffering': 'no',
      Connection: 'keep-alive',
    });
    state.stream = res;
    state.connectedAt = Date.now();
    state.connects += 1;
    note(`controller connected from ${req.socket.remoteAddress}`);
    streamEvent('connect', { from: req.socket.remoteAddress });

    res.write(`retry: 5000\n\nevent: hello\ndata: ${JSON.stringify({ protocol: 1, controller: state.controller, heartbeatS: Math.round(heartbeatMs / 1000) })}\n\n`);
    res.write(`event: frame\ndata: ${JSON.stringify(currentFrame())}\n\n`);
    const heartbeat = setInterval(() => { if (!res.writableEnded) res.write(': hb\n\n'); }, heartbeatMs);
    const started = state.connectedAt;
    req.on('close', () => {
      clearInterval(heartbeat);
      const heldS = Math.round((Date.now() - started) / 1000);
      if (state.stream === res) { state.stream = null; state.connectedAt = null; }
      state.disconnects += 1;
      note(`controller disconnected after ${heldS}s`);
      streamEvent('disconnect', { heldS });
    });
  }

  async function deviceRoute(req, res, route) {
    if (!authorised(req)) return send(res, 401, { error: 'Token missing or not valid' });
    if (req.method === 'GET' && route === '/api/lights/stream') return deviceStream(req, res);
    if (req.method === 'GET' && route === '/api/lights/frame') return send(res, 200, currentFrame());
    if (req.method === 'POST' && route === '/api/lights/status') {
      const body = await readJson(req);
      const first = !state.status;
      state.status = body;
      state.statusAt = Date.now();
      if (first) note(`status: firmware ${body.firmware}, ${ledCounts().join('+')} LEDs, budget ${body.budgetMa} mA`);
      return send(res, 200, { ok: true });
    }
    return send(res, 404, { error: 'Not found' });
  }

  // ── Test page routes (this computer only) ────────────────────────────
  function devState(showToken) {
    const frame = currentFrame();
    const lan = Object.values(os.networkInterfaces()).flat()
      .filter((i) => i && i.family === 'IPv4' && !i.internal).map((i) => `http://${i.address}:${server.address().port}`);
    return {
      urls: lan,
      token: showToken ? state.token : null, // only on the computer that runs the server
      controller: state.controller,
      connected: Boolean(state.stream),
      connectedForS: state.connectedAt ? Math.round((Date.now() - state.connectedAt) / 1000) : null,
      connects: state.connects,
      disconnects: state.disconnects,
      status: state.status,
      statusAgeS: state.statusAt ? Math.round((Date.now() - state.statusAt) / 1000) : null,
      ledCounts: ledCounts(),
      rack: state.rack,
      bottles: state.bottles,
      zones: state.zones,
      map: state.map,
      tune: state.tune,
      frame,
      render: state.lastRender,
      estimate: frames.estimateMa(frame, ledCounts()),
      palette: frames.PALETTE,
      limits: frames.LIMITS,
      log: state.log.slice(-40),
    };
  }

  async function devRoute(req, res, route) {
    if (req.method === 'GET' && route === '/dev/state') return send(res, 200, devState(LOOPBACK.has(req.socket.remoteAddress)));
    const body = req.method === 'GET' ? {} : await readJson(req);

    if (route === '/dev/off') {
      state.raw = null; state.scene = { base: null, highlight: null };
      return send(res, 200, { frame: push('off') });
    }
    if (route === '/dev/probe') {
      const led = Number(body.led);
      if (!Number.isInteger(led) || led < 0) return send(res, 400, { problems: ['led must be an LED number'] });
      return send(res, 200, setRaw([{
        color: body.color || 'FFFFFF', effect: body.effect || 'steady', level: body.level || 60,
        leds: [[body.output || 0, led, body.count || 1]],
      }], body.ttl || 60, `probe LED ${led}`));
    }
    if (route === '/dev/frame') return send(res, 200, setRaw(body.layers, body.ttl, 'typed frame'));
    if (route === '/dev/pattern') {
      const total = ledCounts()[0];
      const n = Math.max(1, Math.min(total, Number(body.n) || total));
      let leds;
      if (body.kind === 'every') leds = Array.from({ length: Math.ceil(total / n) }, (_, i) => [0, i * n, 1]);
      else leds = [[0, 0, body.kind === 'first' ? n : total]];
      return send(res, 200, setRaw([{ color: body.color || 'FFFFFF', effect: body.effect || 'steady', level: body.level || 10, leds }],
        body.ttl || 60, `pattern ${body.kind || 'all'}`));
    }
    if (route === '/dev/tune') {
      const t = { pulseMs: Number(body.pulseMs), pulseMin: Number(body.pulseMin), blinkMs: Number(body.blinkMs) };
      state.tune = Object.values(t).every((v) => Number.isFinite(v) && v > 0) ? t : null;
      persist();
      return send(res, 200, { tune: state.tune, frame: push('tune') });
    }
    if (route === '/dev/rack') {
      const rows = Number(body.rows); const cols = Number(body.cols);
      if (!(Number.isInteger(rows) && rows >= 1 && rows <= 20 && Number.isInteger(cols) && cols >= 1 && cols <= 20)) {
        return send(res, 400, { problems: ['rows and cols must be 1 to 20'] });
      }
      const changed = rows !== state.rack.rows || cols !== state.rack.cols;
      state.rack = { rows, cols };
      state.bottles = {}; state.zones = [];
      if (changed && state.map) { state.map = null; note('the rack changed shape: the map is dropped'); }
      if (Number.isInteger(Number(body.leds)) && Number(body.leds) > 0) state.assumedLeds = Number(body.leds);
      persist();
      return send(res, 200, { rack: state.rack, map: state.map });
    }
    if (route === '/dev/import-rack') {
      const r = body.rack || {};
      if (!(Number.isInteger(r.rows) && r.rows >= 1 && r.rows <= 20 && Number.isInteger(r.cols) && r.cols >= 1 && r.cols <= 20)) {
        return send(res, 400, { problems: ['rack.rows and rack.cols must be 1 to 20'] });
      }
      const changed = r.rows !== state.rack.rows || r.cols !== state.rack.cols;
      state.rack = { rows: r.rows, cols: r.cols, name: r.name || null, id: r.id || null, cellar: r.cellar || null };
      state.bottles = {};
      for (const [place, b] of Object.entries(body.bottles || {})) {
        const n = Number(place);
        if (Number.isInteger(n) && n >= 1 && n <= r.rows * r.cols && b && typeof b.name === 'string') state.bottles[n] = b;
      }
      state.zones = Array.isArray(body.zones) ? body.zones : [];
      if (changed && state.map) { state.map = null; note('the rack changed shape: the map is dropped'); }
      persist();
      note(`rack imported: ${state.rack.name || 'unnamed'}, ${r.rows} x ${r.cols}, ${Object.keys(state.bottles).length} bottles`);
      return send(res, 200, { rack: state.rack, bottles: Object.keys(state.bottles).length, map: state.map });
    }
    if (route === '/dev/suggest') {
      try { return send(res, 200, mapping.suggestRows(body.marked || [], state.rack.rows)); }
      catch (err) { return send(res, 400, { problems: [err.message] }); }
    }
    if (route === '/dev/map' && req.method === 'PUT') {
      const map = buildMap(body);
      const problems = checkMap(map);
      if (problems.length) return send(res, 400, { problems });
      state.map = map; persist();
      note(`map saved: ${map.runs.length} rows`);
      return send(res, 200, { map });
    }
    if (route === '/dev/map' && req.method === 'DELETE') {
      state.map = null; persist();
      return send(res, 200, { map: null });
    }
    if (route === '/dev/draft-place') { // the walk-through: light one place of a map that is not saved yet
      const map = buildMap(body.draft || {});
      const problems = checkMap(map);
      if (problems.length) return send(res, 400, { problems });
      const leds = mapping.ledsForPlace(map, Number(body.place), ledCounts());
      if (!leds) return send(res, 400, { problems: [`Place ${body.place} is not on the strip`] });
      return send(res, 200, { leds, ...setRaw([{ color: '00FF40', effect: 'steady', level: 60, leds: [[leds.output, leds.first, leds.count]] }], 60, `place ${body.place} of the draft`) });
    }
    if (route === '/dev/locate') {
      if (!state.map) return send(res, 400, { problems: ['Save a map first'] });
      let places = (body.places || []).map(Number).filter((p) => Number.isInteger(p) && p >= 1);
      if (typeof body.wine === 'string' && body.wine.trim()) {
        const q = body.wine.trim().toLowerCase();
        places = Object.entries(state.bottles)
          .filter(([, b]) => `${b.name} ${b.producer} ${b.vintage}`.toLowerCase().includes(q)).map(([place]) => Number(place));
      }
      state.raw = null;
      state.scene.highlight = places.length ? { places, until: Date.now() + seconds(body.ttl, 180) * 1000 } : null;
      const frame = push(`find ${places.join(', ') || 'nothing'}`);
      return send(res, 200, { frame, render: state.lastRender });
    }
    if (route === '/dev/lens') {
      if (!state.map) return send(res, 400, { problems: ['Save a map first'] });
      const set = TONE_SETS[body.kind] || TONE_SETS.maturity;
      const only = Array.isArray(body.only) ? new Set(body.only.map(Number)) : null;
      const tones = {};
      const places = state.rack.rows * state.rack.cols;
      const real = Object.keys(state.bottles).length > 0;
      for (const [place, b] of Object.entries(state.bottles)) {
        if (only && !only.has(Number(place))) continue;
        tones[place] = body.kind === 'type' ? b.type : (b.maturity || 'none');
      }
      for (let place = 1; !real && place <= places; place++) {
        // The same made-up cellar every time: about one place in six is empty.
        const mix = (place * 2654435761) >>> 0;
        if (mix % 6 === 0 || (only && !only.has(place))) continue;
        tones[place] = set[(mix >>> 8) % set.length];
      }
      state.raw = null;
      state.scene.base = { tones, level: Number(body.level) || undefined, until: Date.now() + seconds(body.ttl, 300) * 1000 };
      const frame = push(`rack view: ${body.kind || 'maturity'}`);
      return send(res, 200, { frame, render: state.lastRender, tones });
    }
    return send(res, 404, { error: 'Not found' });
  }

  const server = http.createServer(async (req, res) => {
    const route = new URL(req.url, 'http://x').pathname;
    try {
      if (route.startsWith('/api/lights/')) return await deviceRoute(req, res, route);
      if (!lan && !LOOPBACK.has(req.socket.remoteAddress)) return send(res, 403, { error: 'The test page is only open on the computer that runs it. Start the server with --lan to use it from a phone.' });
      if (!pageRequestAllowed(req)) return send(res, 403, { error: 'Open the test page by this computer\'s own address (localhost, or the address the server printed).' });
      if (route.startsWith('/dev/')) return await devRoute(req, res, route);
      if (route === '/favicon.ico') { res.writeHead(204); return res.end(); }
      if (req.method === 'GET' && (route === '/' || route === '/index.html')) {
        res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' });
        return res.end(fs.readFileSync(path.join(__dirname, 'public', 'index.html')));
      }
      return send(res, 404, { error: 'Not found' });
    } catch (err) {
      if (!res.headersSent) send(res, 400, { error: err.message });
      else res.end();
    }
  });

  const close = () => new Promise((resolve) => {
    clearTimeout(timer);
    if (state.stream) state.stream.end();
    server.close(resolve);
    server.closeAllConnections();
  });

  return { server, state, close, currentFrame };
}

if (require.main === module) {
  const port = Number(process.env.PORT) || 8787;
  const lan = process.argv.includes('--lan');
  const app = createApp({ dataDir: process.env.LIGHTS_DATA_DIR || path.join(__dirname, 'data'), lan });
  app.server.listen(port, '::', () => {
    const nets = Object.values(os.networkInterfaces()).flat().filter((i) => i && i.family === 'IPv4' && !i.internal);
    console.log('\nCellarion lights — stand-in server (for testing only)\n');
    console.log(`  Test page (this computer):   http://localhost:${port}`);
    for (const i of nets) console.log(`  Server address for the ESP32: http://${i.address}:${port}`);
    if (lan) for (const i of nets) console.log(`  Test page from a phone:       http://${i.address}:${port}   (--lan: open to the home network)`);
    console.log(`  Token for the ESP32:          ${app.state.token}\n`);
  });
}

module.exports = { createApp, pageRequestAllowed };
