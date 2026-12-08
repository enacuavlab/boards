import { solveOscillation, solverId, solverVersion } from "./solver.js";
// Add a solver here; collection, UI and file format use the same contract.
export const solvers = {
  [solverId]: {
    id: solverId,
    version: solverVersion,
    label: "Damped sinusoid (NLLS)",
    solve: solveOscillation,
  },
};
