'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const {
  runGeometry, ledsForEntry, ledsForPlace, validateMap, suggestRows, gridPlaces, indexPlaces,
} = require('../mapping');

const row = (n, from = 1) => Array.from({ length: n }, (_, i) => [from + i]);
const range = (l) => `${l.first}-${l.first + l.count - 1}`;

test('the design note example: ten places from LED 3 to LED 53', () => {
  const run = { output: 0, ledFirst: 3, ledLast: 53, places: row(10) };
  const { step, width } = runGeometry(run);
  assert.equal(step.toFixed(2), '5.56');
  assert.equal(width, 3);
  const lit = run.places.map((_, i) => range(ledsForEntry(run, i)));
  assert.deepEqual(lit.slice(0, 5), ['2-4', '8-10', '13-15', '19-21', '24-26']);
  assert.equal(lit[9], '52-54');
});

test('a run that walks down the strip mirrors one that walks up', () => {
  const up = { output: 0, ledFirst: 67, ledLast: 117, places: row(10) };
  const down = { output: 0, ledFirst: 117, ledLast: 67, places: row(10) };
  const a = up.places.map((_, i) => range(ledsForEntry(up, i)));
  const b = down.places.map((_, i) => range(ledsForEntry(down, i)));
  assert.equal(b[0], '116-118');
  assert.equal(b[9], '66-68');
  // The same LEDs are used, at most one LED apart from rounding.
  a.reverse().forEach((r, i) => {
    assert.ok(Math.abs(Number(r.split('-')[0]) - Number(b[i].split('-')[0])) <= 1, `${r} vs ${b[i]}`);
  });
});

test('neighbours never share an LED, at any density', () => {
  for (let n = 2; n <= 20; n++) {
    for (let step = 1; step <= 12; step += 0.37) {
      for (const dir of [1, -1]) {
        const span = Math.round(step * (n - 1));
        const run = dir === 1
          ? { output: 0, ledFirst: 5, ledLast: 5 + span, places: row(n) }
          : { output: 0, ledFirst: 5 + span, ledLast: 5, places: row(n) };
        const lit = run.places.map((_, i) => ledsForEntry(run, i)).sort((x, y) => x.first - y.first);
        for (let i = 1; i < lit.length; i++) {
          assert.ok(lit[i].first > lit[i - 1].first + lit[i - 1].count - 1,
            `n=${n} span=${span} dir=${dir}: ${range(lit[i - 1])} and ${range(lit[i])}`);
        }
      }
    }
  }
});

test('at least one LED for every place, however sparse the strip', () => {
  const run = { output: 0, ledFirst: 0, ledLast: 9, places: row(10) };
  assert.equal(runGeometry(run).width, 1);
});

test('a single place uses its own width', () => {
  assert.deepEqual(ledsForEntry({ output: 1, ledFirst: 40, ledLast: 40, places: [[7]] }, 0), { output: 1, first: 39, count: 3 });
  assert.deepEqual(ledsForEntry({ output: 1, ledFirst: 40, ledLast: 40, width: 5, places: [[7]] }, 0), { output: 1, first: 38, count: 5 });
});

test('ledsForPlace: nudges, clipping, places behind, unknown places', () => {
  const map = {
    runs: [
      { output: 0, ledFirst: 1, ledLast: 51, places: row(10) },
      { output: 0, ledFirst: 100, ledLast: 60, places: [[11, 21], [12, 22], [13, 23]] },
    ],
    nudges: [{ place: 3, by: -1 }],
  };
  assert.deepEqual(ledsForPlace(map, 1), { output: 0, first: 0, count: 3, behind: false });
  assert.equal(ledsForPlace(map, 3).first, ledsForEntry(map.runs[0], 2).first - 1);
  assert.equal(ledsForPlace(map, 21).behind, true);
  assert.deepEqual(
    { ...ledsForPlace(map, 21), behind: false },
    ledsForPlace(map, 11),
  );
  assert.equal(ledsForPlace(map, 99), null);
  // The strip ends at LED 52: the last place loses the LEDs past the end.
  const clipped = ledsForPlace(map, 10, [52]);
  assert.equal(clipped.first + clipped.count, 52);
  // Nothing of the place is on the strip.
  assert.equal(ledsForPlace(map, 11, [50]), null);
});

test('a place before LED 0 is cut, never negative', () => {
  const map = { runs: [{ output: 0, ledFirst: 0, ledLast: 50, places: row(10) }] };
  assert.deepEqual(ledsForPlace(map, 1), { output: 0, first: 0, count: 2, behind: false });
});

test('indexPlaces keeps the first mention of a place', () => {
  const index = indexPlaces({ runs: [{ output: 0, ledFirst: 0, ledLast: 9, places: [[1], [2, 5]] }] });
  assert.deepEqual(index.get(5), { run: 0, entry: 1, depth: 1 });
});

test('validateMap accepts a sound snake', () => {
  const map = {
    runs: [
      { output: 0, ledFirst: 3, ledLast: 53, places: gridPlaces(1, 10) },
      { output: 0, ledFirst: 117, ledLast: 67, places: gridPlaces(2, 10) },
    ],
    fill: 0.6,
    nudges: [{ place: 14, by: -1 }],
  };
  assert.deepEqual(validateMap(map, { ledCounts: [300], maxPlace: 20 }), []);
});

test('validateMap names what is wrong', () => {
  const has = (map, opts, text) => {
    const problems = validateMap(map, opts);
    assert.ok(problems.some((p) => p.includes(text)), `${JSON.stringify(problems)} lacks "${text}"`);
  };
  has({ runs: [] }, {}, 'no runs');
  has({ runs: [{ output: 9, ledFirst: 0, ledLast: 9, places: row(2) }] }, {}, 'output');
  has({ runs: [{ output: 0, ledFirst: -1, ledLast: 9, places: row(2) }] }, {}, 'LED numbers');
  has({ runs: [{ output: 0, ledFirst: 0, ledLast: 9, places: [] }] }, {}, 'no places');
  has({ runs: [{ output: 0, ledFirst: 0, ledLast: 9, places: [[1], []] }] }, {}, 'empty');
  has({ runs: [{ output: 0, ledFirst: 0, ledLast: 9, places: [[1], [1]] }] }, {}, 'twice');
  has({ runs: [{ output: 0, ledFirst: 0, ledLast: 9, places: row(2) }] }, { maxPlace: 1 }, 'no place 2');
  has({ runs: [{ output: 0, ledFirst: 0, ledLast: 300, places: row(2) }] }, { ledCounts: [300] }, '300 LEDs');
  has({ runs: [{ output: 0, ledFirst: 0, ledLast: 4, places: row(10) }] }, {}, 'fewer than one LED');
  has({ runs: [{ output: 0, ledFirst: 5, ledLast: 5, places: row(2) }] }, {}, 'same LED');
  has({ runs: [{ output: 0, ledFirst: 0, ledLast: 50, places: row(10) }], fill: 2 }, {}, 'fill');
  has({ runs: [{ output: 0, ledFirst: 0, ledLast: 50, places: row(10) }], nudges: [{ place: 44, by: 1 }] }, {}, 'not in the map');
  has({ runs: [{ output: 0, ledFirst: 0, ledLast: 50, places: row(10) }], nudges: [{ place: 4, by: 99 }] }, {}, 'within');
});

test('two runs may not light the same LEDs, unless one shares', () => {
  const runs = [
    { output: 0, ledFirst: 0, ledLast: 50, places: row(10) },
    { output: 0, ledFirst: 45, ledLast: 95, places: row(10, 11) },
  ];
  assert.ok(validateMap({ runs }).some((p) => p.includes('same LEDs')));
  assert.deepEqual(validateMap({ runs: [runs[0], { ...runs[1], shares: true }] }), []);
  assert.deepEqual(validateMap({ runs: [runs[0], { ...runs[1], output: 1 }] }), []);
});

test('suggestRows fills a snake from rows 1 and 2', () => {
  const { rows, alternates, warnings } = suggestRows([
    { row: 1, ledFirst: 3, ledLast: 53 },
    { row: 2, ledFirst: 117, ledLast: 67 },
  ], 4);
  assert.equal(alternates, true);
  assert.deepEqual(warnings, []);
  assert.deepEqual(rows[2], { row: 3, ledFirst: 131, ledLast: 181, marked: false });
  assert.deepEqual(rows[3], { row: 4, ledFirst: 245, ledLast: 195, marked: false });
  assert.equal(rows[0].marked, true);
});

test('suggestRows keeps the direction for pieces with return wires', () => {
  const { rows, alternates } = suggestRows([
    { row: 1, ledFirst: 0, ledLast: 50 },
    { row: 2, ledFirst: 60, ledLast: 110 },
  ], 3);
  assert.equal(alternates, false);
  assert.deepEqual(rows[2], { row: 3, ledFirst: 120, ledLast: 170, marked: false });
});

test('suggestRows spreads the drift when the last row is marked', () => {
  // Rows are 64 LEDs apart by rows 1 and 2, but the last row (6) sits 8 LEDs
  // further along than that predicts: bends that are a little longer.
  const { rows, warnings } = suggestRows([
    { row: 1, ledFirst: 3, ledLast: 53 },
    { row: 2, ledFirst: 117, ledLast: 67 },
    { row: 6, ledFirst: 381, ledLast: 331 },
  ], 6);
  assert.deepEqual(warnings, []);
  assert.deepEqual(rows[5], { row: 6, ledFirst: 381, ledLast: 331, marked: true });
  // Row 3 would be 131 without the correction; the drift is 8 over rows 2..6,
  // so row 3 takes a quarter of it, row 4 half, row 5 three quarters.
  assert.equal(rows[2].ledFirst, 133);
  assert.equal(rows[3].ledLast, 199);
  assert.equal(rows[4].ledFirst, 265);
});

test('suggestRows warns when the last row runs the unexpected way', () => {
  const { warnings } = suggestRows([
    { row: 1, ledFirst: 3, ledLast: 53 },
    { row: 2, ledFirst: 117, ledLast: 67 },
    { row: 4, ledFirst: 195, ledLast: 245 },
  ], 4);
  assert.equal(warnings.length, 1);
});

test('suggestRows needs rows 1 and 2', () => {
  assert.throws(() => suggestRows([{ row: 1, ledFirst: 0, ledLast: 9 }], 3), /Rows 1 and 2/);
});

test('gridPlaces numbers a grid row by row', () => {
  assert.deepEqual(gridPlaces(2, 3), [[4], [5], [6]]);
});
