// Pure SI signal identification. Parameter order: C, S, omega_d, lambda, b.
export const solverId = "damped-sinusoid-nlls";
export const solverVersion = "1.0.0";
const TAU = 2 * Math.PI;
export function linearSolve(a, b) {
  const n = b.length,
    m = a.map((r, i) => [...r, b[i]]);
  for (let k = 0; k < n; k++) {
    let p = k;
    for (let i = k + 1; i < n; i++)
      if (Math.abs(m[i][k]) > Math.abs(m[p][k])) p = i;
    if (Math.abs(m[p][k]) < 1e-18) return null;
    [m[p], m[k]] = [m[k], m[p]];
    const v = m[k][k];
    for (let j = k; j <= n; j++) m[k][j] /= v;
    for (let i = 0; i < n; i++)
      if (i !== k) {
        const f = m[i][k];
        for (let j = k; j <= n; j++) m[i][j] -= f * m[k][j];
      }
  }
  return m.map((r) => r[n]);
}
function normal(x, y, p) {
  const h = Array.from({ length: 5 }, () => Array(5).fill(0)),
    g = Array(5).fill(0);
  let sse = 0;
  for (let i = 0; i < x.length; i++) {
    const t = x[i],
      e = Math.exp(-p[3] * t),
      c = Math.cos(p[2] * t),
      s = Math.sin(p[2] * t),
      osc = p[0] * c + p[1] * s;
    const r = y[i] - (e * osc + p[4]);
    const j = [e * c, e * s, e * t * (-p[0] * s + p[1] * c), -t * e * osc, 1];
    sse += r * r;
    for (let a = 0; a < 5; a++) {
      g[a] += j[a] * r;
      for (let b = 0; b < 5; b++) h[a][b] += j[a] * j[b];
    }
  }
  return { h, g, sse };
}
function seed(x, y, w, l) {
  const h = Array.from({ length: 3 }, () => Array(3).fill(0)),
    g = [0, 0, 0];
  for (let i = 0; i < x.length; i++) {
    const e = Math.exp(-l * x[i]),
      j = [e * Math.cos(w * x[i]), e * Math.sin(w * x[i]), 1];
    for (let a = 0; a < 3; a++) {
      g[a] += j[a] * y[i];
      for (let b = 0; b < 3; b++) h[a][b] += j[a] * j[b];
    }
  }
  const v = linearSolve(h, g);
  if (!v) return null;
  const p = [v[0], v[1], w, l, v[2]];
  return { p, sse: normal(x, y, p).sse };
}
export function solveOscillation(samples, options = {}) {
  const failure = (message) => ({
    solverId,
    solverVersion,
    success: false,
    warnings: [],
    diagnostics: { error: message },
    options,
  });
  if (!Array.isArray(samples) || samples.length < 30)
    return failure("At least 30 samples are required");
  if (samples.length > 150000) return failure("Select at most 150,000 samples");
  const t0 = samples[0].t,
    x = [],
    y = [],
    steps = [];
  for (let i = 0; i < samples.length; i++) {
    const s = samples[i];
    if (!Number.isFinite(s.t) || !Number.isFinite(s.omega))
      return failure("Non-finite sample");
    if (i && s.t <= samples[i - 1].t)
      return failure("Timestamps must strictly increase");
    x.push(s.t - t0);
    y.push(s.omega);
    if (i) steps.push(s.t - samples[i - 1].t);
  }
  const duration = x.at(-1),
    sorted = [...steps].sort((a, b) => a - b),
    dt = sorted[Math.floor(sorted.length / 2)];
  if (steps.some((s) => s > 1.5 * dt))
    return failure("Sample gaps: select a continuous interval");
  const mean = y.reduce((a, b) => a + b, 0) / y.length,
    sst = y.reduce((a, b) => a + (b - mean) ** 2, 0);
  if (sst / y.length < 1e-12) return failure("Constant or negligible signal");
  const fmin = options.minFrequencyHz ?? 0.15,
    fmax = options.maxFrequencyHz ?? 2.5;
  if (
    ![fmin, fmax, duration].every(Number.isFinite) ||
    !(fmin > 0 && fmax > fmin && fmax < 0.45 / dt && duration > 0)
  )
    return failure("Invalid frequency bounds or sample rate");
  if (duration * fmax < 2)
    return failure("At least two complete oscillations are required");
  const gridCount = Math.max(1, Math.ceil((fmax - fmin) * duration * 8));
  if (!Number.isFinite(gridCount) || gridCount > 8192)
    return failure(
      "Frequency search budget exceeded: select a shorter interval or narrower frequency bounds",
    );
  // Coarse variable projection resolves phase/offset exactly for each frequency/decay seed.
  const stride = Math.max(1, Math.floor(x.length / 1800)),
    sx = x.filter((_, i) => i % stride === 0),
    sy = y.filter((_, i) => i % stride === 0);
  let best = null;
  for (let k = 0; k <= gridCount; k++) {
    const f = fmin + ((fmax - fmin) * k) / gridCount;
    for (const l of [0, 0.02, 0.1, 0.3, 0.7, 1.5]) {
      const s = seed(sx, sy, Math.min(f, fmax) * TAU, l);
      if (s && (!best || s.sse < best.sse)) best = s;
    }
  }
  if (!best) return failure("Cannot initialize fit");
  let p = best.p,
    mu = 1e-3,
    current = normal(x, y, p),
    converged = false,
    iterations = 0;
  for (; iterations < 150; iterations++) {
    const h = current.h.map((r, i) =>
      r.map(
        (v, j) => v + (i === j ? mu * Math.max(current.h[i][i], 1e-12) : 0),
      ),
    );
    const delta = linearSolve(h, current.g);
    if (!delta) break;
    const q = p.map((v, i) => v + delta[i]);
    q[2] = Math.max(fmin * TAU, Math.min(fmax * TAU, q[2]));
    q[3] = Math.max(0, Math.min(3, q[3]));
    const next = normal(x, y, q);
    if (next.sse <= current.sse) {
      const improvement = current.sse - next.sse;
      p = q;
      current = next;
      mu = Math.max(1e-12, mu / 3);
      if (improvement < 1e-11 * Math.max(sst, 1e-12)) {
        converged = true;
        break;
      }
    } else {
      mu *= 10;
      if (mu > 1e14) break;
    }
  }
  const r2 = 1 - current.sse / sst;
  if (!converged || !Number.isFinite(r2) || r2 < 0.5)
    return failure(
      "Fit unstable or signal poorly explained by a damped sinusoid",
    );
  if ((duration * p[2]) / TAU < 2)
    return failure("At least two complete oscillations are required");
  if (p[2] / TAU <= fmin * 1.001 || p[2] / TAU >= fmax * 0.999 || p[3] >= 2.999)
    return failure("Fit reached parameter bounds");
  const warnings = [];
  if (steps.some((s) => Math.abs(s - dt) > 0.05 * dt))
    warnings.push("Nonuniform timestamps");
  if (r2 < 0.95)
    warnings.push(
      "Low fit quality: inspect residual motion and selected interval",
    );
  if (p[2] / TAU < 0.2 || p[2] / TAU > 2)
    warnings.push("Frequency outside expected 0.2–2 Hz range");
  let covariance = null,
    uncertaintyReason = null;
  // Invert a diagonally scaled normal matrix, retaining omega/lambda correlation.
  const scale = current.h.map((r, i) => Math.sqrt(r[i]));
  const scaled = current.h.map((r, i) =>
    r.map((v, j) => v / (scale[i] * scale[j])),
  );
  const columns = scale.map((_, i) =>
    linearSolve(
      scaled,
      scale.map((_, j) => (i === j ? 1 : 0)),
    ),
  );
  if (columns.every(Boolean)) {
    const variance = current.sse / (x.length - 5);
    covariance = current.h.map((r, i) =>
      r.map((_, j) => (columns[j][i] * variance) / (scale[i] * scale[j])),
    );
    if (
      covariance.some((r, i) => !Number.isFinite(r[i]) || r[i] < 0) ||
      p[3] < 1e-7
    ) {
      covariance = null;
      uncertaintyReason =
        "Damping at zero boundary or ill-conditioned covariance";
    }
  } else uncertaintyReason = "Singular parameter covariance";
  if (!covariance)
    warnings.push("Frequency uncertainty unavailable: " + uncertaintyReason);
  return {
    solverId,
    solverVersion,
    options,
    success: true,
    periodDampedS: TAU / p[2],
    angularFrequencyDampedRadS: p[2],
    dampingPerS: p[3],
    amplitudeRadS: Math.hypot(p[0], p[1]),
    phaseRad: Math.atan2(p[0], p[1]),
    offsetRadS: p[4],
    timeOriginS: t0,
    parameterOrder: [
      "cosAmplitude",
      "sinAmplitude",
      "angularFrequencyDampedRadS",
      "dampingPerS",
      "offsetRadS",
    ],
    parameterCovariance: covariance,
    uncertainty: {
      angularFrequencyDampedRadS: covariance
        ? Math.sqrt(covariance[2][2])
        : null,
      dampingPerS: covariance ? Math.sqrt(covariance[3][3]) : null,
      reason: uncertaintyReason,
    },
    quality: { rmseRadS: Math.sqrt(current.sse / x.length), rSquared: r2 },
    fittedCurve: x.map((t, i) => ({
      t: samples[i].t,
      omega:
        Math.exp(-p[3] * t) *
          (p[0] * Math.cos(p[2] * t) + p[1] * Math.sin(p[2] * t)) +
        p[4],
    })),
    diagnostics: {
      iterations,
      converged,
      samples: x.length,
      durationS: duration,
      cycles: (duration * p[2]) / TAU,
    },
    warnings,
  };
}
