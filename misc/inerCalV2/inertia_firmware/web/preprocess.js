// Selection is an explicit copy; raw acquisition samples are never overwritten.
export function selectSamples(samples, selection) {
  if (!selection) return samples.slice();
  if (
    !Array.isArray(selection) ||
    selection.length !== 2 ||
    selection.some((v) => !Number.isFinite(v)) ||
    selection[1] <= selection[0]
  ) {
    throw Error("Invalid fit interval");
  }
  return samples.filter((s) => s.t >= selection[0] && s.t <= selection[1]);
}
export function timingWarnings(samples) {
  if (samples.length < 3) return [];
  const steps = samples.slice(1).map((s, i) => s.t - samples[i].t);
  const sorted = [...steps].sort((a, b) => a - b),
    dt = sorted[Math.floor(sorted.length / 2)];
  const warnings = [];
  if (steps.some((v) => v > 1.5 * dt))
    warnings.push("Sample gaps detected in imported data");
  if (steps.some((v) => Math.abs(v - dt) > 0.05 * dt))
    warnings.push("Nonuniform capture timestamps");
  return warnings;
}
