export function computeInertia(fit, g) {
  if (!fit?.success) throw Error("A successful signal fit is required");
  for (const k of ["massKg", "separationM", "lengthM"])
    if (!Number.isFinite(g[k]) || g[k] <= 0)
      throw Error(k + " must be positive (SI units)");
  for (const k of ["sigmaMassKg", "sigmaSeparationM", "sigmaLengthM"])
    if (!Number.isFinite(g[k]) || g[k] < 0)
      throw Error(k + " must be nonnegative");
  const gravity = g.gravityMps2 ?? 9.80665;
  if (!Number.isFinite(gravity) || gravity <= 0) throw Error("Invalid gravity");
  const w = fit.angularFrequencyDampedRadS,
    l = fit.dampingPerS;
  if (!Number.isFinite(w) || w <= 0 || !Number.isFinite(l) || l < 0)
    throw Error("Invalid dynamic parameters");
  const w0 = Math.hypot(w, l),
    inertia =
      (g.massKg * gravity * g.separationM ** 2) / (4 * g.lengthM * w0 * w0);
  let sigmaW0 = null,
    reason = "Joint frequency/damping covariance unavailable";
  const c = fit.parameterCovariance,
    order = fit.parameterOrder ?? [],
    wi = order.indexOf("angularFrequencyDampedRadS"),
    li = order.indexOf("dampingPerS");
  if (c && wi >= 0 && li >= 0) {
    const variance =
      (w * w * c[wi][wi] + l * l * c[li][li] + 2 * w * l * c[wi][li]) /
      (w0 * w0);
    if (Number.isFinite(variance) && variance >= 0) {
      sigmaW0 = Math.sqrt(variance);
      reason = null;
    }
  }
  return {
    angularFrequencyNaturalRadS: w0,
    periodNaturalS: (2 * Math.PI) / w0,
    inertiaKgM2: inertia,
    sigmaAngularFrequencyNaturalRadS: sigmaW0,
    sigmaInertiaKgM2:
      sigmaW0 === null
        ? null
        : inertia *
          Math.hypot(
            g.sigmaMassKg / g.massKg,
            (2 * g.sigmaSeparationM) / g.separationM,
            g.sigmaLengthM / g.lengthM,
            (2 * sigmaW0) / w0,
          ),
    uncertaintyReason: reason,
    uncertaintyModel:
      "Independent 1-sigma geometry inputs; joint fit covariance; systematic mounting/sensor errors excluded",
  };
}
