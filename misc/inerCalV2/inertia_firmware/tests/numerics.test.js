import { selectSamples, timingWarnings } from "../web/preprocess.js";
import test from "node:test";
import assert from "node:assert/strict";
import { solveOscillation } from "../web/solver.js";
import { computeInertia } from "../web/physics.js";
import { Acquisition, describeStop, importData, exportCSV, exportJSON } from "../web/data.js";
const TAU = 2 * Math.PI;
function signal(
  f = 0.8,
  lambda = 0.08,
  duration = 15,
  noise = 0.001,
  origin = 0,
) {
  let rng = 9234;
  return Array.from({ length: Math.floor(duration * 104) }, (_, i) => {
    const t = i / 104;
    rng = (1664525 * rng + 1013904223) >>> 0;
    return {
      t: t + origin,
      omega:
        0.4 * Math.exp(-lambda * t) * Math.sin(TAU * f * t + 0.7) +
        0.018 +
        (rng / 2 ** 32 - 0.5) * noise,
    };
  });
}
const geometry = {
  massKg: 2,
  separationM: 0.3,
  lengthM: 0.8,
  sigmaMassKg: 0.01,
  sigmaSeparationM: 0.005,
  sigmaLengthM: 0.01,
};
for (const frequency of [0.2, 0.8, 2])
  test(`recover damped signal at ${frequency} Hz with covariance`, () => {
    const fit = solveOscillation(
      signal(frequency, 0.08, frequency === 0.2 ? 30 : 15),
    );
    assert.equal(fit.success, true, JSON.stringify(fit));
    assert.ok(
      Math.abs(fit.angularFrequencyDampedRadS / TAU - frequency) < 0.0001,
    );
    assert.ok(Math.abs(fit.dampingPerS - 0.08) < 0.0002);
    assert.ok(fit.parameterCovariance);
    assert.ok(fit.quality.rSquared > 0.999);
    const r = computeInertia(fit, geometry),
      expected =
        (2 * 9.80665 * 0.3 ** 2) /
        (4 * 0.8 * ((TAU * frequency) ** 2 + 0.08 ** 2));
    assert.ok(Math.abs(r.inertiaKgM2 / expected - 1) < 0.001);
    assert.ok(r.sigmaInertiaKgM2 > 0);
  });
test("selected nonzero time origin and strong damping", () => {
  const fit = solveOscillation(signal(0.6, 0.35, 15, 0.0002, 123));
  assert.equal(fit.success, true);
  assert.ok(Math.abs(fit.dampingPerS - 0.35) < 0.001);
  assert.equal(fit.fittedCurve[0].t, 123);
  assert.ok(Math.abs(fit.phaseRad - 0.7) < 0.001);
});
test("rejects insufficient oscillations, constant signal, gaps, duplicate times and NaN", () => {
  const cases = [
    signal(0.2, 0.08, 2),
    signal().map((s) => ({ ...s, omega: 1 })),
    signal().filter((_, i) => i !== 105),
    signal().filter((_, i) => i < 100 || i > 110),
    [
      { t: 1, omega: 2 },
      { t: 1, omega: 3 },
    ],
    signal().map((s, i) => (i === 55 ? { ...s, t: NaN } : s)),
  ];
  for (const data of cases) assert.equal(solveOscillation(data).success, false);
});
test("natural-frequency uncertainty includes frequency/damping covariance", () => {
  const fit = {
    success: true,
    angularFrequencyDampedRadS: 3,
    dampingPerS: 4,
    parameterOrder: ["angularFrequencyDampedRadS", "dampingPerS"],
    parameterCovariance: [
      [0.04, 0.015],
      [0.015, 0.09],
    ],
  };
  const result = computeInertia(fit, geometry),
    expected = Math.sqrt((9 * 0.04 + 16 * 0.09 + 24 * 0.015) / 25);
  assert.ok(
    Math.abs(result.sigmaAngularFrequencyNaturalRadS - expected) < 1e-12,
  );
  fit.parameterCovariance = null;
  assert.equal(computeInertia(fit, geometry).sigmaInertiaKgM2, null);
  assert.throws(() => computeInertia(fit, { ...geometry, separationM: 0 }));
});
test("zero damping is reported without unjustified Gaussian uncertainty", () => {
  const fit = solveOscillation(signal(0.9, 0, 10, 0));
  assert.equal(fit.success, true);
  assert.ok(fit.dampingPerS < 1e-7);
  assert.equal(fit.parameterCovariance, null);
  assert.equal(computeInertia(fit, geometry).sigmaInertiaKgM2, null);
});
test("CSV / JSON raw data, selection and metadata round trips", () => {
  const s = {
    samples: signal(0.8, 0.1, 3),
    geometry,
    metadata: { sampleRateHz: 104, calibration: { vertical: [0, 0, 1] } },
    selection: [0.1, 2],
    warnings: ["Example"],
    selectedSolver: "damped-sinusoid-nlls",
    solverOptions: {},
  };
  for (const [name, text] of [
    ["x.json", exportJSON(s)],
    ["x.csv", exportCSV(s)],
  ]) {
    const d = importData(text, name);
    assert.deepEqual(d.samples, s.samples);
    assert.deepEqual(d.geometry, geometry);
    assert.deepEqual(d.selection, s.selection);
    assert.deepEqual(d.metadata, s.metadata);
  }
  assert.throws(() => importData("t_s,omega_rad_s\n1,2\n0,3", "x.csv"));
  assert.throws(() => importData("t,omega\n0,1", "x.csv"));
  assert.throws(() =>
    importData(exportJSON({ ...s, selection: ["bad", 2] }), "x.json"),
  );
});
test("batch sequence gaps, duplicates, saturation and interrupted connection are explicit", () => {
  const a = new Acquisition();
  a.start({ protocolVersion: 1, acquisitionId: "a", sampleRateHz: 104 });
  a.receive({
    acquisitionId: "a",
    sequence: 0,
    firstIndex: 0,
    omega: [0.1, 0.2],
  });
  a.receive({
    acquisitionId: "a",
    sequence: 2,
    firstIndex: 4,
    omega: [0.3],
    saturatedSamples: 1,
  });
  assert.equal(a.session.samples[2].t, 4 / 104);
  assert.equal(a.session.warnings.length, 2);
  assert.throws(() =>
    a.receive({ acquisitionId: "b", sequence: 3, firstIndex: 5, omega: [0.4] }),
  );
  assert.throws(() =>
    a.receive({ acquisitionId: "a", sequence: 2, firstIndex: 4, omega: [0.3] }),
  );
  a.stop("connection_lost");
  assert.equal(a.session.samples.length, 3);
  assert.ok(a.session.warnings.some((w) => w.includes("connection_lost")));
});

test("device backlog and stop reasons are reported in user terms", () => {
  const a = new Acquisition();
  a.start({
    protocolVersion: 1,
    acquisitionId: "a",
    sampleRateHz: 208,
    sampleBufferCapacity: 8192,
  });
  a.receive({
    acquisitionId: "a",
    sequence: 0,
    firstIndex: 0,
    omega: [0.1],
    bufferedSamples: 2048,
  });
  const b = a.backlogStatus();
  assert.equal(b.samples, 2048);
  assert.ok(Math.abs(b.seconds - 2048 / 208) < 1e-9);
  assert.equal(b.fraction, 0.25);
  a.stop("sample_buffer_overflow", "Device buffer full");
  assert.equal(a.backlog, 0);
  assert.ok(
    a.session.warnings.some(
      (w) => w.includes("sample_buffer_overflow") && w.includes("WiFi"),
    ),
  );
  assert.equal(describeStop("new_code", "Device text"), "Device text");
  assert.equal(describeStop("new_code"), "new_code");
});

test("delivery stalls are detected while recording and counted", () => {
  let now = 0;
  const a = new Acquisition(() => now);
  a.start({ protocolVersion: 1, sampleRateHz: 52, acquisitionId: "s" });
  const batch = (sequence) =>
    a.receive({ acquisitionId: "s", sequence, firstIndex: sequence * 5, omega: [0, 0, 0, 0, 0] });
  now = 100;
  batch(0);
  now = 1000;
  assert.equal(a.deliveryStatus().stalledS, 0);
  now = 3100; // 3 s of silence, then a burst
  assert.ok(Math.abs(a.deliveryStatus().stalledS - 3) < 1e-9);
  batch(1);
  batch(2);
  assert.deepEqual(a.deliveryStatus(), { stalledS: 0, stalls: 1, longestStallS: 3 });
  now = 7100;
  batch(3);
  assert.equal(a.deliveryStatus().stalls, 2);
  assert.equal(a.deliveryStatus().longestStallS, 4);
  a.stop("manual");
  now = 20000;
  assert.equal(a.deliveryStatus().stalledS, 0); // not recording: no stall
  assert.equal(a.deliveryStatus().stalls, 2); // kept for the stop notice
});

test("recordings are re-timed with the measured sensor rate at stop", () => {
  const a = new Acquisition();
  a.start({ protocolVersion: 1, acquisitionId: "r", sampleRateHz: 208 });
  a.receive({
    acquisitionId: "r",
    sequence: 0,
    firstIndex: 0,
    omega: [0, 0, 0],
    measuredRateHz: 212.6,
  });
  a.receive({ acquisitionId: "r", sequence: 1, firstIndex: 3, omega: [0] });
  assert.equal(a.session.samples[3].t, 3 / 208);
  a.stop("manual", undefined, 212.65);
  assert.equal(a.session.samples[3].t, 3 / 212.65);
  assert.deepEqual(a.session.metadata.timeBase.rateHz, 212.65);
  assert.equal(a.session.warnings.length, 0);
  a.applyTimeBase(100); // applied once only
  assert.equal(a.session.samples[3].t, 3 / 212.65);
  // Connection lost: falls back to the last rate carried by a batch.
  const b = new Acquisition();
  b.start({ protocolVersion: 1, acquisitionId: "s", sampleRateHz: 52 });
  b.receive({ acquisitionId: "s", sequence: 0, firstIndex: 0, omega: [0, 0], measuredRateHz: 53.16 });
  b.stop("connection_lost");
  assert.equal(b.session.samples[1].t, 1 / 53.16);
  // No measurement: nominal time base, explicitly flagged.
  const c = new Acquisition();
  c.start({ protocolVersion: 1, acquisitionId: "u", sampleRateHz: 104 });
  c.receive({ acquisitionId: "u", sequence: 0, firstIndex: 0, omega: [0, 0] });
  c.stop("manual");
  assert.equal(c.session.samples[1].t, 1 / 104);
  assert.equal(c.session.metadata.timeBase.source, "nominal");
  assert.ok(c.session.warnings.some((w) => w.includes("nominal")));
});

test("selection and fitting preserve frozen raw samples; import reports single gaps", () => {
  const raw = signal(0.8, 0.08, 8).map(Object.freeze),
    before = JSON.stringify(raw);
  Object.freeze(raw);
  const selected = selectSamples(raw, [1, 7]);
  assert.ok(selected !== raw);
  assert.ok(selected.every((s) => s.t >= 1 && s.t <= 7));
  assert.equal(solveOscillation(selected).success, true);
  assert.equal(JSON.stringify(raw), before);
  const gap = raw.filter((_, i) => i !== 200);
  assert.ok(timingWarnings(gap).some((w) => w.includes("gaps")));
  const imported = importData(
    exportCSV({ samples: gap, warnings: [] }),
    "gap.csv",
  );
  assert.ok(imported.warnings.some((w) => w.includes("gaps")));
});

test("rejects pathological durations/options with a bounded search", () => {
  assert.equal(
    solveOscillation(
      Array.from({ length: 40 }, (_, i) => ({
        t: i * 1e-312,
        omega: Math.sin(i),
      })),
    ).success,
    false,
  );
  assert.equal(
    solveOscillation(signal(), { minFrequencyHz: NaN }).success,
    false,
  );
  assert.equal(
    solveOscillation(signal(), { maxFrequencyHz: Infinity }).success,
    false,
  );
  assert.equal(
    solveOscillation(
      signal().map((s) => ({ ...s, t: s.t * 100 })),
      { minFrequencyHz: 0.0001, maxFrequencyHz: 2.5 },
    ).success,
    false,
  );
});
