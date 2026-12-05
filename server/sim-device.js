'use strict';

/**
 * A simulated light controller: does what the ESP32 firmware does, in a
 * terminal. Connects to the stream, shows each frame as a line of coloured
 * blocks, goes dark when the time is up, reports its status.
 *
 *   node sim-device.js --url http://localhost:8787 --token cel_… [--leds 300] [--budget 500]
 *
 * Also the second client of the protocol: if this and the firmware agree,
 * the protocol is clear enough to build from.
 */

const { EventEmitter } = require('node:events');

const IDLE_MA = 1;
const CHANNEL_MA = 20;
// The power rules of the firmware (firmware/lib/lightcore/src/compose.h):
// layers under the top one are dimmed first, down to this share of their
// brightness, before everything is dimmed together.
const LOWER_FLOOR = 0.1;
// Kept aside from the budget for the first LED's set-up and BOOT signals:
// their brightest colour adds up to this (firmware: lc::MAX_LOOK_SUM).
const MAX_LOOK_SUM = 76;

/** Split a byte stream into Server-Sent Events: emits (event, data) and 'comment'. */
class SseParser extends EventEmitter {
  constructor() { super(); this.buffer = ''; this.event = ''; this.data = []; }

  feed(text) {
    this.buffer += text;
    let end;
    while ((end = this.buffer.indexOf('\n')) !== -1) {
      const line = this.buffer.slice(0, end).replace(/\r$/, '');
      this.buffer = this.buffer.slice(end + 1);
      this.line(line);
    }
  }

  line(line) {
    if (line === '') {
      if (this.data.length) this.emit('event', this.event || 'message', this.data.join('\n'));
      this.event = ''; this.data = [];
      return;
    }
    if (line.startsWith(':')) { this.emit('comment', line.slice(1).trim()); return; }
    const colon = line.indexOf(':');
    const field = colon === -1 ? line : line.slice(0, colon);
    const value = colon === -1 ? '' : line.slice(colon + 1).replace(/^ /, '');
    if (field === 'event') this.event = value;
    else if (field === 'data') this.data.push(value);
  }
}

/** Paint a frame onto a strip: per LED { r, g, b, level, effect, layer } or null. */
function paint(frame, leds) {
  const strip = new Array(leds).fill(null);
  (frame.layers || []).forEach((layer, index) => {
    const r = parseInt(layer.color.slice(0, 2), 16);
    const g = parseInt(layer.color.slice(2, 4), 16);
    const b = parseInt(layer.color.slice(4, 6), 16);
    const level = Math.max(1, Math.min(100, layer.level || 100));
    const effect = ['steady', 'pulse', 'blink'].includes(layer.effect) ? layer.effect : 'steady';
    for (const [output, first, count] of layer.leds || []) {
      if (output !== 0) continue;
      for (let i = Math.max(0, first); i < first + count && i < leds; i++) strip[i] = { r, g, b, level, effect, layer: index };
    }
  });
  return strip;
}

/**
 * The power budget, by the firmware's rules: the layers under the top one
 * (the last layer that lights an LED) and dimmer than it are dimmed first,
 * down to a tenth; then everything together. Room is kept for the first
 * LED's signals and for every lit LED's lowest step (a dimmed LED never
 * goes fully dark). Returns the factors of the two groups, `scale` (the top
 * layer's), and the estimate.
 */
function budgetScale(strip, budgetMa) {
  const idle = strip.length * IDLE_MA;
  const step = CHANNEL_MA / 255;
  const lit = strip.filter(Boolean);
  if (!lit.length) return { lower: 1, upper: 1, scale: 1, topLevel: 0, estMa: idle };
  const top = lit.reduce((t, p) => Math.max(t, p.layer), -1);
  const topLevel = lit.find((p) => p.layer === top).level;
  let lowerMa = 0; let upperMa = 0;
  for (const p of lit) {
    const ma = ((p.r + p.g + p.b) / 255) * CHANNEL_MA * (p.level / 100);
    if (p.level >= topLevel) upperMa += ma; else lowerMa += ma;
  }
  const reserve = (MAX_LOOK_SUM / 255) * CHANNEL_MA + lit.length * step;
  const room = Math.max(0, budgetMa - idle - reserve);
  let lower = 1; let upper = 1;
  if (lowerMa + upperMa > room) {
    if (LOWER_FLOOR * lowerMa + upperMa <= room) {
      lower = (room - upperMa) / lowerMa;
    } else {
      const s = room / (LOWER_FLOOR * lowerMa + upperMa);
      lower = LOWER_FLOOR * s;
      upper = s;
    }
  }
  return { lower, upper, scale: upper, topLevel, estMa: idle + lower * lowerMa + upper * upperMa };
}

function draw(strip, fit) {
  let out = '';
  for (const p of strip) {
    if (!p) { out += '\x1b[38;2;40;40;40m·'; continue; }
    const f = (p.level / 100) * (p.level >= fit.topLevel ? fit.upper : fit.lower);
    const boost = (v) => Math.min(255, Math.round(60 + v * (0.35 + 0.65 * f))); // readable in a terminal
    const mark = p.effect === 'pulse' ? '◆' : p.effect === 'blink' ? '▲' : '█';
    out += `\x1b[38;2;${boost(p.r)};${boost(p.g)};${boost(p.b)}m${mark}`;
  }
  return `${out}\x1b[0m`;
}

async function run({ url, token, leds, budget, quiet }) {
  const headers = { Authorization: `Bearer ${token}` };
  const say = (text) => { if (!quiet) console.log(`${new Date().toISOString().slice(11, 19)}  ${text}`); };
  let wait = 1000;
  const darkFit = { lower: 1, upper: 1, scale: 1, topLevel: 0, estMa: leds * IDLE_MA };
  let frames = 0; let reconnects = -1; let dark = null; let last = darkFit;
  const started = Date.now();

  const report = () => fetch(`${url}/api/lights/status`, {
    method: 'POST',
    headers: { ...headers, 'Content-Type': 'application/json' },
    body: JSON.stringify({
      protocol: 1, firmware: 'sim-0.1', outputs: [{ leds, kind: 'rgb' }], budgetMa: budget, rssi: -50,
      uptimeS: Math.round((Date.now() - started) / 1000), frames, reconnects: Math.max(0, reconnects), estMa: Math.round(last.estMa), scale: Number(last.scale.toFixed(3)),
      lowerScale: Number(last.lower.toFixed(3)), upperScale: Number(last.upper.toFixed(3)),
    }),
  }).catch(() => {});

  const show = (frame) => {
    frames += 1;
    clearTimeout(dark);
    const strip = paint(frame, leds);
    last = budgetScale(strip, budget);
    const lit = strip.filter(Boolean).length;
    const dimmed = last.upper < 1 ? `, all dimmed to ${Math.round(last.upper * 100)} %`
      : last.lower < 1 ? `, the lower layers dimmed to ${Math.round(last.lower * 100)} %` : '';
    say(`frame ${frame.rev}: ${lit} LED(s) lit, ttl ${frame.ttl}s, about ${Math.round(last.estMa)} mA${dimmed ? `${dimmed} by the ${budget} mA budget` : ''}`);
    if (!quiet) console.log(draw(strip, last));
    if (lit && frame.ttl > 0) dark = setTimeout(() => { say('time is up: dark'); last = darkFit; }, frame.ttl * 1000);
    report();
  };

  for (;;) {
    reconnects += 1;
    try {
      const res = await fetch(`${url}/api/lights/stream`, { headers: { ...headers, Accept: 'text/event-stream' } });
      if (res.status !== 200) {
        say(`the server answered ${res.status}`);
        wait = res.status === 401 || res.status === 403 ? 60000 : wait;
        throw new Error(`status ${res.status}`);
      }
      const parser = new SseParser();
      parser.on('event', (event, data) => {
        if (event === 'hello') { wait = 1000; say(`connected: ${data}`); report(); }
        else if (event === 'frame') show(JSON.parse(data));
      });
      const decoder = new TextDecoder();
      for await (const chunk of res.body) parser.feed(decoder.decode(chunk, { stream: true }));
      say('the server closed the stream');
    } catch (err) {
      say(`not connected (${err.message}); trying again in ${Math.round(wait / 1000)}s`);
    }
    await new Promise((r) => setTimeout(r, wait));
    wait = Math.min(60000, wait * 2);
  }
}

if (require.main === module) {
  const arg = (name, fallback) => {
    const i = process.argv.indexOf(`--${name}`);
    return i !== -1 && process.argv[i + 1] ? process.argv[i + 1] : fallback;
  };
  const token = arg('token', process.env.LIGHTS_TOKEN);
  if (!token) { console.error('Give the token: --token cel_… (the stand-in server prints it when it starts)'); process.exit(1); }
  run({ url: arg('url', 'http://localhost:8787').replace(/\/$/, ''), token, leds: Number(arg('leds', 300)), budget: Number(arg('budget', 500)), quiet: false });
}

module.exports = { SseParser, paint, budgetScale };
