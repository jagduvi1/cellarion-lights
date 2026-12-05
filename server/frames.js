'use strict';

/**
 * Frames: what one controller must show right now.
 *
 *   { rev, ttl, layers: [{ color, effect, level, leds: [[output, first, count]] }] }
 *
 * Layers are painted in order; a later one wins where two overlap. The
 * format and its limits are the design note, section 3.
 */

const { indexPlaces, ledsForPlace } = require('./mapping');

const LIMITS = Object.freeze({ outputs: 8, leds: 2048, layers: 32, ranges: 1024, bytes: 16 * 1024, ttl: 3600 });
const EFFECTS = Object.freeze(['steady', 'pulse', 'blink']);

// LED colours for each tone. Start values: they are chosen on the real rack,
// where the screen's soft colours look pale.
const PALETTE = Object.freeze({
  locate: '00FF40',
  'not-ready': '7A00FF',
  early: '0050FF',
  peak: '00FF30',
  late: 'FF7000',
  declining: 'FF0000',
  none: '404040',
  red: 'FF0018',
  white: 'FFD060',
  'rosé': 'FF4080',
  sparkling: '80FF20',
  dessert: 'FF9000',
  fortified: 'B03000',
  other: '606060',
  free: '00C0FF',
});

const LEVELS = Object.freeze({ highlight: 100, base: 25 });

/** Sort ranges and join the ones that touch or overlap. */
function mergeRanges(ranges) {
  const sorted = ranges.slice().sort((a, b) => a[0] - b[0] || a[1] - b[1]);
  const out = [];
  for (const [output, first, count] of sorted) {
    const prev = out[out.length - 1];
    if (prev && prev[0] === output && first <= prev[1] + prev[2]) {
      prev[2] = Math.max(prev[2], first + count - prev[1]);
    } else {
      out.push([output, first, count]);
    }
  }
  return out;
}

/**
 * Turn a scene into layers.
 *
 *   base      { tones: { [place]: tone } }   the rack's colours, dim
 *   highlight { places: [place, …] }          bottles to find, bright, pulsing
 *
 * A highlighted place that is behind another (two deep) blinks instead of
 * pulsing. Returns { layers, lit, missing, truncated }: `missing` are places
 * the map does not reach.
 */
function renderLayers(map, { base = null, highlight = null } = {}, ledCounts = null) {
  const index = indexPlaces(map);
  const groups = new Map(); // "color|effect|level" → ranges, in paint order
  const missing = [];
  let lit = 0;

  const add = (place, color, effect, level) => {
    const leds = ledsForPlace(map, place, ledCounts, index);
    if (!leds) { missing.push(place); return; }
    const behindEffect = leds.behind && effect === 'pulse' ? 'blink' : effect;
    const key = `${color}|${behindEffect}|${level}`;
    if (!groups.has(key)) groups.set(key, []);
    groups.get(key).push([leds.output, leds.first, leds.count]);
    lit++;
  };

  if (base) {
    for (const [place, tone] of Object.entries(base.tones)) {
      add(Number(place), PALETTE[tone] || PALETTE.none, 'steady', base.level || LEVELS.base);
    }
  }
  if (highlight) {
    for (const place of highlight.places) {
      add(place, highlight.color || PALETTE.locate, 'pulse', highlight.level || LEVELS.highlight);
    }
  }

  let layers = [...groups.entries()].map(([key, ranges]) => {
    const [color, effect, level] = key.split('|');
    return { color, effect, level: Number(level), leds: mergeRanges(ranges) };
  });

  let truncated = false;
  if (layers.length > LIMITS.layers) { layers = layers.slice(-LIMITS.layers); truncated = true; }
  let ranges = layers.reduce((n, l) => n + l.leds.length, 0);
  while (ranges > LIMITS.ranges && layers.length > 1) {
    ranges -= layers[0].leds.length;
    layers.shift();
    truncated = true;
  }
  return { layers, lit, missing, truncated };
}

/** Problems with a frame someone typed by hand; empty when it is sound. */
function validateFrame(frame) {
  const problems = [];
  if (!frame || !Array.isArray(frame.layers)) return ['layers must be a list'];
  if (frame.layers.length > LIMITS.layers) problems.push(`At most ${LIMITS.layers} layers`);
  let ranges = 0;
  frame.layers.forEach((layer, i) => {
    const label = `Layer ${i + 1}`;
    if (typeof layer.color !== 'string' || !/^[0-9a-fA-F]{6}$/.test(layer.color)) problems.push(`${label}: color must be six hex digits`);
    if (layer.effect !== undefined && !EFFECTS.includes(layer.effect)) problems.push(`${label}: effect must be one of ${EFFECTS.join(', ')}`);
    if (layer.level !== undefined && !(Number.isInteger(layer.level) && layer.level >= 1 && layer.level <= 100)) problems.push(`${label}: level must be 1 to 100`);
    if (!Array.isArray(layer.leds)) { problems.push(`${label}: leds must be a list`); return; }
    for (const range of layer.leds) {
      ranges++;
      const ok = Array.isArray(range) && range.length === 3 && range.every(Number.isInteger)
        && range[0] >= 0 && range[0] < LIMITS.outputs && range[1] >= 0 && range[2] >= 1 && range[1] + range[2] <= LIMITS.leds;
      if (!ok) { problems.push(`${label}: a range must be [output, first LED, how many]`); break; }
    }
  });
  if (ranges > LIMITS.ranges) problems.push(`At most ${LIMITS.ranges} ranges`);
  if (frame.ttl !== undefined && !(Number.isInteger(frame.ttl) && frame.ttl >= 0 && frame.ttl <= LIMITS.ttl)) problems.push(`ttl must be 0 to ${LIMITS.ttl} seconds`);
  return problems;
}

/**
 * What a frame draws, in mA, by the sums the firmware's power budget starts
 * from (firmware/lib/lightcore/src/compose.h): every LED draws `idleMa`
 * while dark, and each colour channel adds up to `channelMa` at full
 * brightness. Effects count at their brightest. The firmware also keeps room
 * for its signal LED and each lit LED's lowest step; this estimate does not.
 */
function estimateMa(frame, ledCounts, { idleMa = 1, channelMa = 20 } = {}) {
  const total = (ledCounts || []).reduce((n, c) => n + (c || 0), 0);
  const perLed = new Map(); // "output:led" → mA above idle; later layers overwrite
  for (const layer of frame.layers || []) {
    const r = parseInt(layer.color.slice(0, 2), 16);
    const g = parseInt(layer.color.slice(2, 4), 16);
    const b = parseInt(layer.color.slice(4, 6), 16);
    const mA = ((r + g + b) / 255) * channelMa * ((layer.level || 100) / 100);
    for (const [output, first, count] of layer.leds) {
      const limit = ledCounts && Number.isInteger(ledCounts[output]) ? ledCounts[output] : Infinity;
      for (let led = first; led < first + count && led < limit; led++) perLed.set(`${output}:${led}`, mA);
    }
  }
  let lit = 0;
  for (const mA of perLed.values()) lit += mA;
  return { idle: total * idleMa, lit, total: total * idleMa + lit, leds: perLed.size };
}

module.exports = { LIMITS, EFFECTS, PALETTE, LEVELS, mergeRanges, renderLayers, validateFrame, estimateMa };
