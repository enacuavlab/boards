import { solvers } from "./registry.js";
import { computeInertia } from "./physics.js";
self.onmessage = ({ data }) => {
  try {
    const solver = solvers[data.solverId];
    if (!solver) throw Error("Unknown solver");
    const fit = solver.solve(data.samples, data.options ?? {});
    if (!fit.success) throw Error(fit.diagnostics.error);
    self.postMessage({ fit, result: computeInertia(fit, data.geometry) });
  } catch (e) {
    self.postMessage({ error: e.message });
  }
};

self.postMessage({ type: "ready" });
