'use strict';

/**
 * LED mapping: which LEDs sit behind which place of a rack.
 *
 * A light map is a list of RUNS. A run is a stretch of one output (strip)
 * that passes behind a line of places:
 *
 *   { output, ledFirst, ledLast, places: [[1], [2], … ] }
 *
 * ledFirst is the LED behind the middle of the first entry of `places`,
 * ledLast the LED behind the middle of the last. The entries in between are
 * spread evenly. A run that walks down the strip (a snake's return row) has
 * ledFirst > ledLast; nothing else marks its direction.
 *
 * An entry of `places` is a list because places can share LEDs (the front
 * and the back bottle of a two-deep shelf). The second and later places of
 * an entry are "behind".
 *
 * Pure functions, no I/O: written to move into Cellarion's backend as they
 * are. The sums are the ones in the design note, section 5.
 */

const DEFAULT_FILL = 0.6;
const SINGLE_ENTRY_WIDTH = 3;
const MAX_OUTPUTS = 8;
const MAX_NUDGE = 20;

/** Step between two places and the number of LEDs one place lights. */
function runGeometry(run, fill = DEFAULT_FILL) {
  const n = run.places.length;
  const span = run.ledLast - run.ledFirst;
  const step = n > 1 ? Math.abs(span) / (n - 1) : 0;
  const width = n > 1
    ? Math.max(1, Math.round(fill * step))
    : Math.max(1, run.width || SINGLE_ENTRY_WIDTH);
  return { n, span, step, width };
}

/** The LED behind the middle of entry `i` (may be a fraction). */
function centreOf(run, i) {
  const n = run.places.length;
  if (n <= 1) return run.ledFirst;
  return run.ledFirst + ((run.ledLast - run.ledFirst) * i) / (n - 1);
}

/** The LEDs entry `i` of a run lights: { output, first, count }. */
function ledsForEntry(run, i, fill = DEFAULT_FILL, nudge = 0) {
  const { width } = runGeometry(run, fill);
  const first = Math.round(centreOf(run, i) - (width - 1) / 2) + nudge;
  return { output: run.output, first, count: width };
}

/** place → { run, entry, depth } for every place a map names. */
function indexPlaces(map) {
  const index = new Map();
  map.runs.forEach((run, r) => {
    run.places.forEach((entry, e) => {
      entry.forEach((place, depth) => {
        if (!index.has(place)) index.set(place, { run: r, entry: e, depth });
      });
    });
  });
  return index;
}

/**
 * The LEDs behind one place, clipped to the strip:
 * { output, first, count, behind } or null when the map does not name the
 * place or nothing of it is on the strip. `ledCounts[output]` is the length
 * of each strip as the device reported it; without it nothing is clipped at
 * the far end.
 */
function ledsForPlace(map, place, ledCounts = null, index = null) {
  const at = (index || indexPlaces(map)).get(place);
  if (!at) return null;
  const run = map.runs[at.run];
  const nudge = (map.nudges || []).find((n) => n.place === place);
  const fill = map.fill || DEFAULT_FILL;
  let { output, first, count } = ledsForEntry(run, at.entry, fill, nudge ? nudge.by : 0);
  if (first < 0) { count += first; first = 0; }
  const limit = ledCounts && Number.isInteger(ledCounts[output]) ? ledCounts[output] : null;
  if (limit !== null && first + count > limit) count = limit - first;
  if (count <= 0) return null;
  return { output, first, count, behind: at.depth > 0 };
}

/** The lowest and highest LED a run can light (its widths included). */
function runExtent(run, fill = DEFAULT_FILL) {
  const a = ledsForEntry(run, 0, fill);
  const b = ledsForEntry(run, run.places.length - 1, fill);
  return {
    low: Math.min(a.first, b.first),
    high: Math.max(a.first + a.count - 1, b.first + b.count - 1),
  };
}

const isIndex = (v) => Number.isInteger(v) && v >= 0;

/**
 * Check a map before it is saved. Returns a list of problems, empty when the
 * map is sound. `ledCounts[output]` as in ledsForPlace; `maxPlace` is the
 * rack's highest place number when known.
 */
function validateMap(map, { ledCounts = null, maxPlace = null } = {}) {
  const problems = [];
  if (!map || !Array.isArray(map.runs) || map.runs.length === 0) return ['The map has no runs'];
  const fill = map.fill === undefined ? DEFAULT_FILL : map.fill;
  if (typeof fill !== 'number' || !(fill >= 0.1 && fill <= 1)) problems.push('fill must be between 0.1 and 1');

  const seen = new Set();
  map.runs.forEach((run, r) => {
    const label = `Run ${r + 1}`;
    if (!isIndex(run.output) || run.output >= MAX_OUTPUTS) { problems.push(`${label}: output must be 0 to ${MAX_OUTPUTS - 1}`); return; }
    if (!isIndex(run.ledFirst) || !isIndex(run.ledLast)) { problems.push(`${label}: ledFirst and ledLast must be LED numbers`); return; }
    if (!Array.isArray(run.places) || run.places.length === 0) { problems.push(`${label}: no places`); return; }
    for (const entry of run.places) {
      if (!Array.isArray(entry) || entry.length === 0) { problems.push(`${label}: an entry of places is empty`); return; }
      for (const place of entry) {
        if (!Number.isInteger(place) || place < 1) { problems.push(`${label}: ${place} is not a place number`); return; }
        if (maxPlace !== null && place > maxPlace) problems.push(`${label}: the rack has no place ${place}`);
        if (seen.has(place)) problems.push(`Place ${place} is in the map twice`);
        seen.add(place);
      }
    }
    const limit = ledCounts && Number.isInteger(ledCounts[run.output]) ? ledCounts[run.output] : null;
    if (limit !== null && (run.ledFirst >= limit || run.ledLast >= limit)) {
      problems.push(`${label}: the strip on output ${run.output} has ${limit} LEDs`);
    }
    const { n, step } = runGeometry(run, fill);
    if (n > 1 && step < 1) problems.push(`${label}: ${n} places on ${Math.abs(run.ledLast - run.ledFirst) + 1} LEDs, fewer than one LED for each place`);
    if (n > 1 && run.ledFirst === run.ledLast) problems.push(`${label}: the first and the last place are on the same LED`);
  });

  // Two runs on one output may not light the same LEDs, unless one says it
  // shares (the upper layer of a double-height row lies in the valleys of
  // the row below).
  if (problems.length === 0) {
    const extents = map.runs.map((run) => ({ run, ...runExtent(run, fill) }));
    for (let a = 0; a < extents.length; a++) {
      for (let b = a + 1; b < extents.length; b++) {
        const x = extents[a]; const y = extents[b];
        if (x.run.output !== y.run.output || x.run.shares || y.run.shares) continue;
        if (x.low <= y.high && y.low <= x.high) problems.push(`Run ${a + 1} and run ${b + 1} use the same LEDs (${Math.max(x.low, y.low)} to ${Math.min(x.high, y.high)})`);
      }
    }
  }

  for (const nudge of map.nudges || []) {
    if (!seen.has(nudge.place)) problems.push(`Nudge for place ${nudge.place}, which is not in the map`);
    if (!Number.isInteger(nudge.by) || Math.abs(nudge.by) > MAX_NUDGE) problems.push(`Nudge for place ${nudge.place} must be a whole number within ±${MAX_NUDGE}`);
  }
  return problems;
}

/**
 * Fill in every row from a few marked ones.
 *
 * `marked` holds { row, ledFirst, ledLast } for row 1, row 2 and, better,
 * the last row. Rows 1 and 2 give the distance between two rows along the
 * strip and whether the direction turns at each row (a snake) or stays
 * (pieces with return wires). The last row, when marked, corrects the drift
 * that unequal bends add up: the difference is spread over the rows between
 * row 2 and the last.
 *
 * Returns { rows: [{ row, ledFirst, ledLast, marked }], alternates,
 * warnings }.
 */
function suggestRows(marked, rowCount) {
  const by = new Map(marked.map((m) => [m.row, m]));
  const r1 = by.get(1); const r2 = by.get(2);
  if (!r1 || !r2) throw new Error('Rows 1 and 2 must be marked');
  const start = (m) => Math.min(m.ledFirst, m.ledLast);
  const length = (m) => Math.abs(m.ledLast - m.ledFirst);
  const forward = (m) => m.ledLast >= m.ledFirst;

  const pitch = start(r2) - start(r1);
  const alternates = forward(r1) !== forward(r2);
  const warnings = [];

  const last = rowCount > 2 ? by.get(rowCount) : null;
  const drift = last ? start(last) - (start(r1) + (rowCount - 1) * pitch) : 0;

  const rows = [];
  for (let row = 1; row <= rowCount; row++) {
    const own = by.get(row);
    if (own) { rows.push({ row, ledFirst: own.ledFirst, ledLast: own.ledLast, marked: true }); continue; }
    const like = alternates && row % 2 === 0 ? r2 : r1;
    const share = last ? (row - 2) / (rowCount - 2) : 0;
    const s = Math.round(start(r1) + (row - 1) * pitch + drift * share);
    const len = length(like);
    rows.push(forward(like)
      ? { row, ledFirst: s, ledLast: s + len, marked: false }
      : { row, ledFirst: s + len, ledLast: s, marked: false });
  }

  if (last) {
    const expected = alternates && rowCount % 2 === 0 ? forward(r2) : forward(r1);
    if (forward(last) !== expected) warnings.push(`Row ${rowCount} runs the other way than rows 1 and 2 predict`);
  }
  if (rows.some((r) => r.ledFirst < 0 || r.ledLast < 0)) warnings.push('Some rows would start before the first LED');
  return { rows, alternates, warnings };
}

/** Places of a plain grid, row by row (Cellarion's numbering for a grid rack). */
function gridPlaces(row, cols) {
  return Array.from({ length: cols }, (_, c) => [(row - 1) * cols + c + 1]);
}

module.exports = {
  DEFAULT_FILL, MAX_OUTPUTS, MAX_NUDGE,
  runGeometry, centreOf, ledsForEntry, indexPlaces, ledsForPlace, runExtent,
  validateMap, suggestRows, gridPlaces,
};
