'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { mergeRanges, renderLayers, validateFrame, estimateMa, PALETTE, LIMITS } = require('../frames');
const { gridPlaces } = require('../mapping');

const map = {
  runs: [
    { output: 0, ledFirst: 3, ledLast: 53, places: gridPlaces(1, 10) },
    { output: 0, ledFirst: 117, ledLast: 67, places: gridPlaces(2, 10) },
  ],
};

test('mergeRanges joins ranges that touch or overlap, per output', () => {
  assert.deepEqual(mergeRanges([[0, 10, 3], [0, 2, 3], [0, 5, 2], [1, 5, 2], [0, 12, 4]]),
    [[0, 2, 5], [0, 10, 6], [1, 5, 2]]);
});

test('finding one bottle: one bright pulsing layer', () => {
  const { layers, lit, missing } = renderLayers(map, { highlight: { places: [2] } }, [300]);
  assert.deepEqual(layers, [{ color: PALETTE.locate, effect: 'pulse', level: 100, leds: [[0, 8, 3]] }]);
  assert.equal(lit, 1);
  assert.deepEqual(missing, []);
});

test('the base is painted first, the highlight on top', () => {
  const { layers } = renderLayers(map, {
    base: { tones: { 1: 'peak', 2: 'peak', 3: 'late' } },
    highlight: { places: [2] },
  }, [300]);
  assert.deepEqual(layers.map((l) => `${l.effect}:${l.level}`), ['steady:25', 'steady:25', 'pulse:100']);
  assert.deepEqual(layers[0], { color: PALETTE.peak, effect: 'steady', level: 25, leds: [[0, 2, 3], [0, 8, 3]] });
  assert.deepEqual(layers[2].leds, [[0, 8, 3]]);
});

test('a place the map does not reach is reported, not lit', () => {
  const { lit, missing } = renderLayers(map, { highlight: { places: [5, 99] } }, [300]);
  assert.equal(lit, 1);
  assert.deepEqual(missing, [99]);
});

test('a bottle behind another blinks instead of pulsing', () => {
  const deep = { runs: [{ output: 0, ledFirst: 0, ledLast: 20, places: [[1, 4], [2, 5], [3, 6]] }] };
  const { layers } = renderLayers(deep, { highlight: { places: [1, 5] } });
  assert.deepEqual(layers.map((l) => l.effect).sort(), ['blink', 'pulse']);
});

test('an unknown tone falls back to the neutral colour', () => {
  const { layers } = renderLayers(map, { base: { tones: { 1: 'no-such-tone' } } });
  assert.equal(layers[0].color, PALETTE.none);
});

test('validateFrame accepts the example of the design note', () => {
  assert.deepEqual(validateFrame({
    ttl: 180,
    layers: [
      { color: 'FF8000', effect: 'steady', level: 25, leds: [[0, 57, 3], [0, 63, 3]] },
      { color: '00FF40', effect: 'pulse', level: 100, leds: [[0, 12, 3]] },
    ],
  }), []);
});

test('validateFrame names what is wrong', () => {
  const has = (frame, text) => {
    const problems = validateFrame(frame);
    assert.ok(problems.some((p) => p.includes(text)), `${JSON.stringify(problems)} lacks "${text}"`);
  };
  has({}, 'layers');
  has({ layers: [{ color: 'red', leds: [] }] }, 'six hex digits');
  has({ layers: [{ color: 'FF0000', effect: 'strobe', leds: [] }] }, 'effect');
  has({ layers: [{ color: 'FF0000', level: 0, leds: [] }] }, 'level');
  has({ layers: [{ color: 'FF0000', leds: [[0, 5]] }] }, 'range');
  has({ layers: [{ color: 'FF0000', leds: [[8, 0, 1]] }] }, 'range');
  has({ layers: [{ color: 'FF0000', leds: [[0, 2047, 2]] }] }, 'range');
  has({ layers: [], ttl: LIMITS.ttl + 1 }, 'ttl');
  has({ layers: Array.from({ length: 33 }, () => ({ color: 'FF0000', leds: [] })) }, 'layers');
});

test('estimateMa: dark LEDs count, a later layer replaces an earlier one', () => {
  const dark = estimateMa({ layers: [] }, [300]);
  assert.deepEqual(dark, { idle: 300, lit: 0, total: 300, leds: 0 });

  // Three LEDs, pure green, full level: 3 × 20 mA.
  const one = estimateMa({ layers: [{ color: '00FF00', level: 100, leds: [[0, 10, 3]] }] }, [300]);
  assert.equal(one.lit, 60);
  assert.equal(one.total, 360);

  // Full white on top of the same LEDs replaces the green: 3 × 60 mA.
  const two = estimateMa({ layers: [
    { color: '00FF00', level: 100, leds: [[0, 10, 3]] },
    { color: 'FFFFFF', level: 100, leds: [[0, 10, 3]] },
  ] }, [300]);
  assert.equal(two.lit, 180);

  // A quarter level draws a quarter; LEDs past the end of the strip draw nothing.
  const dim = estimateMa({ layers: [{ color: '00FF00', level: 25, leds: [[0, 298, 10]] }] }, [300]);
  assert.equal(dim.lit, 10);
  assert.equal(dim.leds, 2);
});
