import "./layout.js";
import { selectSamples } from "./preprocess.js";
import {
  Acquisition,
  describeStop,
  importData,
  exportJSON,
  exportCSV,
} from "./data.js";
import { Chart } from "./chart.js";
import { solvers } from "./registry.js";
const $ = (id) => document.getElementById(id),
  acquisition = new Acquisition();
let ws = null,
  connected = false,
  device = null,
  reconnectTimer = null,
  worker = null,
  workerReady = false,
  solving = false,
  startPending = false,
  settingsDirty = false;
let calibrationRun = null;
let intervalPending = false;
let intervalSession = null,
  intervalBounds = null;
let calibrationFeedback = {
  title: "No calibration running.",
  detail: "",
  state: "idle",
  fraction: 0,
};
const calibrationNames = {
  quick: "Quick gyro",
  six_face: "Six-face",
  vertical: "Vertical axis",
};
const calibrationFaces = ["+X", "−X", "+Y", "−Y", "+Z", "−Z"];
// Form lengths use centimetres; solver and file formats retain SI units.
const geometryFields = {
  massKg: ["massKg", 1],
  separationM: ["separationCm", 0.01],
  lengthM: ["lengthCm", 0.01],
  sigmaMassKg: ["sigmaMassKg", 1],
  sigmaSeparationM: ["sigmaSeparationCm", 0.01],
  sigmaLengthM: ["sigmaLengthCm", 0.01],
  gravityMps2: ["gravityMps2", 1],
};
const geometryKeys = Object.keys(geometryFields);
const parameterStorageKey = "inertia-meter-parameters-v1";
const geometryInput = (key) => $(geometryFields[key][0]);
function readGeometry() {
  return Object.fromEntries(
    geometryKeys.map((key) => [
      key,
      geometryInput(key).value === ""
        ? null
        : Number(geometryInput(key).value) * geometryFields[key][1],
    ]),
  );
}
const chart = new Chart($("plot"), (range) => setSelection(range));
for (const s of Object.values(solvers)) {
  const o = document.createElement("option");
  o.value = s.id;
  o.textContent = s.label;
  $("solver").append(o);
}
// Only explicitly saved parameters persist; acquisition samples stay in RAM.
try {
  const saved = JSON.parse(localStorage.getItem(parameterStorageKey));
  if (saved && saved.geometry && solvers[saved.solverId]) {
    const defaults = geometryKeys.map((key) => geometryInput(key).value);
    for (const key of geometryKeys)
      if (Number.isFinite(saved.geometry[key]))
        geometryInput(key).value = saved.geometry[key] / geometryFields[key][1];
    if ($("solveForm").checkValidity()) {
      $("solver").value = saved.solverId;
      $("parameterStatus").textContent = "Saved parameters restored";
    } else {
      geometryKeys.forEach(
        (key, i) => (geometryInput(key).value = defaults[i]),
      );
    }
  }
} catch {
  // Storage may be unavailable in private browsing; the form remains usable.
}
function notice(message) {
  $("notice").textContent = message;
}
function send(type, params = {}) {
  if (!connected || ws?.readyState !== WebSocket.OPEN) {
    notice("Device disconnected. Received data remains available.");
    return false;
  }
  ws.send(JSON.stringify({ type, ...params }));
  return true;
}
let lastImuReading = null;
let lastDeviceMessageAt = 0,
  visibleSince = performance.now(),
  liveRefreshRequested = false;
function showImuReading(reading, message = "Live values unavailable") {
  const valid =
    reading?.valid === true &&
    [reading.gyroRadS, reading.accelMps2].every(
      (values) =>
        Array.isArray(values) &&
        values.length === 3 &&
        values.every(Number.isFinite),
    );
  for (const [prefix, values] of [
    ["gyro", reading?.gyroRadS],
    ["accel", reading?.accelMps2],
  ])
    ["X", "Y", "Z"].forEach((axis, i) => {
      $(prefix + axis).textContent = valid ? values[i].toFixed(3) : "—";
    });
  for (const [id, value] of [
    ["gyroVertical", reading?.gyroVerticalRadS],
    ["accelVertical", reading?.accelVerticalMps2],
  ])
    $(id).textContent =
      valid && Number.isFinite(value) ? value.toFixed(3) : "—";
  lastImuReading = valid
    ? performance.now() - (reading.sampleAgeMs ?? 0)
    : null;
  if (valid) liveRefreshRequested = false;
  $("imuReadingWarning").hidden = !connected || (valid && !reading.saturated);
  $("imuReadingWarning").textContent = valid
    ? "Sensor saturation — check motion / range"
    : message;
}
// A stall shows precisely when no message arrives: re-render on a timer.
setInterval(() => {
  if (acquisition.active) renderCaptureState();
}, 500);
// Display freshness is technical housekeeping, never user activity.
setInterval(() => {
  if (!connected || document.hidden) return;
  const now = performance.now();
  if (now - visibleSince < 3000) return;
  if (
    lastImuReading !== null &&
    now - lastImuReading > 3000 &&
    !liveRefreshRequested
  ) {
    liveRefreshRequested = true;
    send("get_status");
  }
  if (lastImuReading !== null && now - lastImuReading > 5000)
    showImuReading(null, "Sensor values stale — waiting for a new reading");
  if (
    now - lastDeviceMessageAt > 8000 &&
    !acquisition.active &&
    !calibrationRun &&
    device?.state === "idle"
  ) {
    notice("Device communication stalled — reconnecting…");
    ws.close();
  }
}, 1000);
document.addEventListener("visibilitychange", () => {
  if (!document.hidden) {
    visibleSince = performance.now();
    if (connected) send("get_status");
  }
});
function renderCalibration() {
  let feedback = calibrationFeedback;
  if (calibrationRun?.cancelRequested)
    feedback = {
      title: "Cancelling calibration…",
      detail: "Waiting for device confirmation.",
      state: "pending",
      fraction: null,
    };
  else if (!calibrationRun && device?.state === "calibrating")
    feedback = {
      title: "Calibration running on another connection.",
      detail: "Wait for it to finish before starting a new calibration.",
      state: "pending",
      fraction: null,
    };
  $("calibrationFeedback").dataset.state = feedback.state;
  const error =
    calibrationRun?.warning ||
    (["error", "warning"].includes(feedback.state) ? feedback.title : "");
  $("calibrationError").textContent = error;
  $("calibrationError").hidden = !error;
  $("calibrationFeedback").hidden = !feedback.detail && !calibrationRun;
  $("calibrationProgress").textContent = feedback.title;
  $("calibrationProgress").title = feedback.title;
  $("calibrationProgress").hidden = feedback.state === "idle";
  $("calibrationDetail").textContent = feedback.detail;
  $("calProgress").hidden = feedback.state === "idle";
  if (feedback.fraction === null) $("calProgress").removeAttribute("value");
  else $("calProgress").value = feedback.fraction;
  $("cancelCalibration").disabled =
    !connected || !calibrationRun || calibrationRun.cancelRequested;
  $("cancelCalibration").textContent = calibrationRun?.cancelRequested
    ? "Cancelling…"
    : "Cancel calibration";
  $("captureFace").hidden =
    !calibrationRun ||
    calibrationRun.phase !== "waiting" ||
    calibrationRun.cancelRequested;
  $("captureFace").disabled = !connected;
  if (calibrationRun?.phase === "waiting")
    $("captureFace").textContent =
      `Capture ${calibrationFaces[calibrationRun.face]} face`;
}
function finishCalibration(message, state = "error") {
  calibrationRun = null;
  calibrationFeedback = {
    title: message,
    detail: "",
    state,
    fraction: state === "success" ? 1 : 0,
  };
}
function calibrationProgress(d) {
  calibrationRun ??= { kind: d.kind };
  const run = calibrationRun;
  run.kind = d.kind;
  run.face = d.face;
  run.phase = d.waitingForFace ? "waiting" : "collecting";
  const fraction = Math.max(0, Math.min(1, d.fraction));
  const overall =
    d.overallFraction ??
    (d.kind === "six_face"
      ? (d.face + (d.waitingForFace ? 0 : fraction)) / 6
      : fraction);
  const remaining =
    d.remainingS ?? (d.kind === "vertical" ? 5 : 3) * (1 - fraction);
  const counter =
    Number.isFinite(d.collectedSamples) && Number.isFinite(d.targetSamples)
      ? ` · ${d.collectedSamples}/${d.targetSamples} samples`
      : "";
  const face = calibrationFaces[d.face];
  calibrationFeedback = {
    title:
      d.kind === "six_face"
        ? `Face ${d.face + 1}/6 · ${face} up · ${d.waitingForFace ? "waiting for capture" : Math.round(fraction * 100) + "% captured"}`
        : `${calibrationNames[d.kind]} calibration · ${Math.round(fraction * 100)}%`,
    detail: d.waitingForFace
      ? `${run.warning ? run.warning + ". " : ""}${d.face}/6 faces captured. Position ${face} upwards, then press Capture face.`
      : `${d.kind === "vertical" ? (d.message ?? "Averaging residual pendulum motion") : "Keep the instrument still"} · ${remaining.toFixed(1)} s remaining${counter}`,
    state: run.warning && d.waitingForFace ? "warning" : run.phase,
    fraction: overall,
  };
}
// Repeated multi-second stalls with an empty device buffer: the data is held
// in the radio link, almost always by this computer's WiFi power saving.
function powerSaveHint() {
  const ua = navigator.userAgent,
    ssid = device?.ssid ?? "<network>";
  const how = /Android|iPhone|iPad/.test(ua)
    ? "disable battery/WiFi power saving"
    : /Windows/.test(ua)
      ? "set the WiFi adapter power saving to Maximum Performance (Device Manager → adapter → Power Management / Advanced)"
      : /Linux/.test(ua)
        ? `run: nmcli connection modify "${ssid}" 802-11-wireless.powersave 2, then reconnect`
        : "disable WiFi power saving on this computer";
  return `this computer's WiFi power saving is delaying data; to fix it, ${how}`;
}
// Recording progress, plus the device-side delivery backlog when the WiFi
// link falls behind: the recording is intact but arrives late.
function renderCaptureState() {
  const n = chart.samples.length;
  let text = `Idle · ${n} samples`,
    lagging = false;
  if (acquisition.active && acquisition.stopping)
    text =
      `Stopping · ${n} samples` +
      (acquisition.backlog
        ? ` · sending the last ${acquisition.backlog}`
        : "");
  else if (acquisition.active) {
    const b = acquisition.backlogStatus();
    text = `Recording · ${n} samples`;
    if (b.seconds >= 0.5) {
      text += ` · ${b.seconds.toFixed(1)} s behind (device buffer ${Math.round(b.fraction * 100)} %)`;
      lagging = b.fraction >= 0.25;
    }
    if (lagging) text += " — slow WiFi: move closer to the device";
    const d = acquisition.deliveryStatus();
    if (d.stalledS) {
      text += ` · no data for ${Math.floor(d.stalledS)} s: WiFi link stalled, the device keeps recording`;
      lagging = true;
    }
    if (d.stalls >= 2) text += ` — ${powerSaveHint()}`;
  }
  $("captureState").textContent = text;
  $("captureState").classList.toggle("warning", lagging);
}
function refresh() {
  chart.samples = acquisition.session.samples;
  chart.selection = acquisition.session.selection;
  chart.fit = acquisition.session.fit?.fittedCurve ?? [];
  chart.interactive = !solving && !acquisition.active;
  chart.draw();
  $("dataWarnings").textContent = acquisition.session.warnings.join(" · ");
  renderCaptureState();
  const busy =
    Boolean(calibrationRun) || (device?.state && device.state !== "idle");
  $("start").disabled =
    !connected || busy || acquisition.active || startPending || solving;
  $("stop").disabled = !connected || !acquisition.active || acquisition.stopping;
  $("import").disabled = acquisition.active || startPending || solving;
  $("solve").disabled =
    !workerReady ||
    solving ||
    acquisition.active ||
    startPending ||
    chart.samples.length < 30;
  $("rangeLabel").textContent = chart.selection
    ? `${chart.selection[0].toFixed(1)}–${chart.selection[1].toFixed(1)} s`
    : "Entire acquisition";
  const range = committedInterval();
  // Device-status refreshes must not reformat draft text such as "0" or "".
  // Only replace the fields when the committed interval or recording changes.
  if (
    intervalSession !== acquisition.session ||
    Boolean(range) !== Boolean(intervalBounds) ||
    (range && range.some((value, i) => value !== intervalBounds[i]))
  )
    syncIntervalFields();
  for (const b of document.querySelectorAll("[data-cal]"))
    b.disabled = !connected || busy;
  renderCalibration();
  for (const b of document.querySelectorAll(
    "#wifiForm button,#settingsForm button",
  ))
    b.disabled = !connected || busy;
  for (const k of geometryKeys) geometryInput(k).disabled = solving;
  $("solver").disabled = solving;
  $("saveParameters").disabled = solving;
  for (const id of ["all", "applySelection", "selectionStart", "selectionEnd"])
    $(id).disabled = solving || acquisition.active;
}
function invalidateFit() {
  delete acquisition.session.fit;
  delete acquisition.session.result;
  $("result").textContent = "Ready to fit selected signal.";
  $("diagnostics").textContent = "";
}
function committedInterval() {
  const { samples, selection } = acquisition.session;
  return samples.length
    ? (selection ?? [samples[0].t, samples.at(-1).t])
    : null;
}
function syncIntervalFields() {
  const range = committedInterval();
  intervalSession = acquisition.session;
  intervalBounds = range ? [...range] : null;
  ["selectionStart", "selectionEnd"].forEach((id, i) => {
    $(id).value = range ? range[i].toFixed(1) : "";
  });
  intervalPending = false;
  $("applySelection").hidden = true;
}
function updateIntervalButton() {
  const range = committedInterval();
  // Compare against the displayed precision, retaining full precision for
  // graph selections and exact recording boundaries until the user edits.
  intervalPending =
    Boolean(range) &&
    ["selectionStart", "selectionEnd"].some(
      (id, i) => $(id).valueAsNumber !== Number(range[i].toFixed(1)),
    );
  $("applySelection").hidden = !intervalPending;
}
function setSelection(range) {
  if (solving || acquisition.active) return;
  const data = acquisition.session.samples;
  if (!data.length) return;
  if (range) {
    range = [Math.max(data[0].t, range[0]), Math.min(data.at(-1).t, range[1])];
    if (!range.every(Number.isFinite) || range[1] <= range[0]) {
      notice("Choose an increasing interval within the acquisition.");
      return;
    }
  }
  acquisition.session.selection = range;
  syncIntervalFields();
  invalidateFit();
  refresh();
}
function showResult() {
  const { result: r, fit } = acquisition.session;
  if (!r || !fit) return;
  const uncertainty =
    r.sigmaInertiaKgM2 === null
      ? `Uncertainty unavailable: ${r.uncertaintyReason}`
      : `± ${r.sigmaInertiaKgM2.toPrecision(3)} kg·m² (modeled 1σ)`;
  $("result").textContent =
    `Iᶻ = ${r.inertiaKgM2.toPrecision(6)} kg·m²\n${uncertainty}\nNatural period: ${r.periodNaturalS.toFixed(5)} s · damped period: ${fit.periodDampedS.toFixed(5)} s\nDamping λ: ${fit.dampingPerS.toPrecision(4)} s⁻¹ · RMSE: ${fit.quality.rmseRadS.toPrecision(3)} rad/s · R²: ${fit.quality.rSquared.toFixed(5)}`;
  $("diagnostics").textContent = JSON.stringify(
    {
      solver: fit.solverId,
      version: fit.solverVersion,
      ...fit.diagnostics,
      warnings: fit.warnings,
      uncertaintyModel: r.uncertaintyModel,
    },
    null,
    2,
  );
}
function deviceStatus(d) {
  device = d;
  if (!d.imuReady) showImuReading(null, "IMU unavailable");
  const c = d.calibration ?? {};
  $("deviceStatus").textContent =
    `${d.networkMode} · ${d.ssid} · ${d.connected ? "connected" : "connecting"} · IP ${d.ip} · ${d.state} · IMU ${d.imuReady ? "ready" : "missing"} · firmware ${d.firmwareVersion}` +
    (d.alert ? ` · last alert: ${d.alert}` : "");
  $("deviceStatus").title = [
    d.sampleBufferCapacity &&
      `Sample buffer peak ${d.sampleBufferHighWater}/${d.sampleBufferCapacity}`,
    Number.isFinite(d.maxSensorServiceGapMs) &&
      `max sensor service gap ${d.maxSensorServiceGapMs} ms`,
    d.fifoBurstRead !== undefined &&
      `FIFO ${d.fifoBurstRead ? "burst" : "word"} reads`,
    Number.isFinite(d.freeHeapBytes) && `free heap ${d.freeHeapBytes} B`,
  ]
    .filter(Boolean)
    .join(" · ");
  $("battery").textContent =
    `Battery ${Number(d.batteryV).toFixed(2)} V · ~${Number(d.batteryPercent).toFixed(0)}%${d.batteryLow ? " · LOW" : ""}`;
  $("battery").title = "Battery percentage is an estimate based on voltage";
  $("calibrationValidity").textContent =
    `Calibration: gyro ${c.gyroValid ? "valid" : "required"} · accel ${c.accelValid ? "valid" : "nominal"} · vertical ${c.verticalValid ? "calibrated" : "required"}`;
  $("calibrationValidity").title = c.calibratedAt ?? "";
  if (!settingsDirty) {
    for (const k of ["sampleRateHz", "gyroRangeDps", "batteryDividerRatio"])
      if (d[k] !== undefined) $(k).value = d[k];
  }
  refresh();
}
function receive(d) {
  switch (d.type) {
    case "imu_reading":
      showImuReading(d, d.reason ?? "Sensor reading unavailable");
      break;
    case "device_status":
      if (d.protocolVersion !== 1) throw Error("Unsupported device protocol");
      deviceStatus(d);
      break;
    case "acquisition_started":
      if (!startPending) throw Error("Unrequested acquisition");
      startPending = false;
      acquisition.start(d);
      intervalPending = false;
      chart.view = null;
      invalidateFit();
      notice(
        "Recording. Stop manually when several oscillations have been captured.",
      );
      break;
    case "samples":
      try {
        acquisition.receive(d);
      } catch (e) {
        acquisition.warn(e.message);
        send("stop_acquisition");
        acquisition.stop("invalid_stream");
        throw e;
      }
      break;
    case "acquisition_stopping":
      if (
        acquisition.active &&
        d.acquisitionId === acquisition.session.metadata.acquisitionId
      ) {
        acquisition.stopping = true;
        if (Number.isInteger(d.pendingSamples))
          acquisition.backlog = d.pendingSamples;
        notice(
          d.reason === "manual"
            ? "Stopping: delivering the samples already recorded…"
            : `Stopping: ${describeStop(d.reason, d.message)}. Delivering the samples already recorded…`,
        );
      }
      break;
    case "acquisition_stopped":
      if (d.acquisitionId === acquisition.session.metadata.acquisitionId) {
        acquisition.stop(d.reason, d.message, d.measuredRateHz);
        acquisition.session.stop = d;
        const received = acquisition.session.samples.length;
        if (d.unsentSamples)
          acquisition.warn(
            `${d.unsentSamples} recorded samples were never delivered`,
          );
        if (d.emittedSamples !== received)
          acquisition.warn("Device/browser sample counts differ");
        if (d.saturatedSamples)
          acquisition.warn("Gyroscope saturation detected");
        const timeBase = acquisition.session.metadata.timeBase ?? {},
          duration = acquisition.session.samples.at(-1)?.t ?? 0,
          rateNote =
            timeBase.nominalRateHz !== undefined
              ? ` Time base: measured sensor rate ${timeBase.rateHz.toFixed(2)} Hz (nominal ${timeBase.nominalRateHz}).`
              : "";
        const delivery = acquisition.deliveryStatus(),
          stallNote =
            delivery.stalls >= 2
              ? ` Data arrived late ${delivery.stalls} times (up to ${delivery.longestStallS.toFixed(1)} s): ${powerSaveHint()}.`
              : "";
        notice(
          (d.reason === "manual" && !d.incomplete
            ? `Acquisition complete: ${received} samples (${duration.toFixed(1)} s).`
            : `Acquisition stopped: ${describeStop(d.reason, d.message)}. ${received} samples received.`) +
            rateNote +
            stallNote,
        );
      }
      break;
    case "calibration_progress":
      calibrationProgress(d);
      break;
    case "calibration_result": {
      if (device?.state === "calibrating")
        device = { ...device, state: "idle" };
      const cancelled = d.cancelled || d.message === "Cancelled";
      finishCalibration(
        cancelled
          ? "Calibration cancelled. Previous calibration kept."
          : d.message,
        d.success ? "success" : cancelled ? "cancelled" : "error",
      );
      notice(calibrationFeedback.title);
      break;
    }
    case "sleeping":
      if (calibrationRun)
        finishCalibration("Calibration interrupted: device sleeping.");
      showImuReading(null, "Device sleeping");
      if (acquisition.active) acquisition.stop("device_sleep");
      notice(
        "Device entering sleep: " +
          d.reason +
          ". Data and calculations remain available in this tab.",
      );
      break;
    case "wifi_saved":
      $("password").value = "";
      notice(
        "WiFi saved. Join the configured network, then open inertia.local.",
      );
      break;
    case "error":
      if (calibrationRun && d.code === "calibration_motion") {
        calibrationRun.warning = d.message;
      } else if (
        calibrationRun &&
        (calibrationRun.phase === "starting" || calibrationRun.cancelRequested)
      ) {
        finishCalibration(d.message);
      }
      startPending = false;
      notice(`${d.code}: ${d.message}`);
      break;
  }
  refresh();
}
function connect() {
  $("connection").textContent = "Connecting…";
  ws = new WebSocket(`ws://${location.hostname}:81/`);
  ws.onopen = () => {
    connected = true;
    lastDeviceMessageAt = visibleSince = performance.now();
    liveRefreshRequested = false;
    $("connection").textContent = "Device connected";
    refresh();
  };
  ws.onmessage = (e) => {
    lastDeviceMessageAt = performance.now();
    try {
      receive(JSON.parse(e.data));
    } catch (err) {
      notice(err.message);
      refresh();
    }
  };
  ws.onclose = () => {
    connected = false;
    startPending = false;
    if (acquisition.active) acquisition.stop("connection_lost");
    device = null;
    $("battery").textContent = "Battery —";
    $("calibrationValidity").textContent =
      "Calibration: unavailable while disconnected";
    if (calibrationRun)
      finishCalibration(
        "Calibration interrupted: connection lost. Check saved calibration after reconnecting.",
      );
    showImuReading(null, "Disconnected — live sensor values unavailable");
    $("connection").textContent = "Disconnected · data kept";
    $("captureFace").hidden = true;
    refresh();
    clearTimeout(reconnectTimer);
    reconnectTimer = setTimeout(connect, 3000);
  };
  ws.onerror = () => {
    $("connection").textContent = "Connection unavailable";
  };
}
$("start").onclick = () => {
  if (send("start_acquisition")) {
    startPending = true;
    refresh();
  }
};
$("stop").onclick = () => {
  if (!send("stop_acquisition")) return;
  acquisition.stopping = true;
  refresh();
};
$("all").onclick = () => setSelection(null);
$("resetView").onclick = () => {
  chart.view = null;
  chart.draw();
};
$("dragMode").onchange = () => {
  chart.mode = $("dragMode").value;
};
function applyInterval() {
  if (!intervalPending) {
    syncIntervalFields();
    return;
  }
  setSelection([
    Math.round($("selectionStart").valueAsNumber * 10) / 10,
    Math.round($("selectionEnd").valueAsNumber * 10) / 10,
  ]);
}
$("applySelection").onclick = applyInterval;
for (const id of ["selectionStart", "selectionEnd"]) {
  $(id).addEventListener("input", updateIntervalButton);
  $(id).addEventListener("keydown", (event) => {
    if (event.key !== "Enter") return;
    event.preventDefault();
    applyInterval();
  });
}
for (const b of document.querySelectorAll("[data-cal]"))
  b.onclick = () => {
    calibrationRun = {
      kind: b.dataset.cal,
      phase: "starting",
      cancelRequested: false,
    };
    calibrationFeedback = {
      title: `Starting ${calibrationNames[b.dataset.cal]} calibration…`,
      detail: "Waiting for the device. You can cancel now.",
      state: "pending",
      fraction: null,
    };
    if (
      !send("start_calibration", {
        kind: b.dataset.cal,
        calibratedAt: new Date().toISOString(),
      })
    )
      finishCalibration("Calibration could not start: device disconnected.");
    refresh();
  };
$("cancelCalibration").onclick = () => {
  if (!calibrationRun || calibrationRun.cancelRequested) return;
  calibrationRun.cancelRequested = true;
  if (!send("cancel_calibration"))
    finishCalibration("Cancellation unconfirmed: device disconnected.");
  refresh();
};
$("captureFace").onclick = () => {
  if (
    !calibrationRun ||
    calibrationRun.phase !== "waiting" ||
    calibrationRun.cancelRequested
  )
    return;
  calibrationRun.phase = "starting_face";
  calibrationRun.warning = null;
  calibrationFeedback = {
    title: "Starting face capture…",
    detail: "Keep the instrument still. You can cancel at any time.",
    state: "pending",
    fraction: null,
  };
  if (!send("calibration_face"))
    finishCalibration("Face capture could not start: device disconnected.");
  refresh();
};
$("wifiForm").onsubmit = (e) => {
  e.preventDefault();
  send("save_wifi", { ssid: $("ssid").value, password: $("password").value });
};
$("settingsForm").addEventListener("input", () => {
  settingsDirty = true;
});
$("settingsForm").onsubmit = (e) => {
  e.preventDefault();
  if (
    send(
      "save_settings",
      Object.fromEntries(
        ["sampleRateHz", "gyroRangeDps", "batteryDividerRatio"].map((k) => [
          k,
          Number($(k).value),
        ]),
      ),
    )
  )
    settingsDirty = false;
};
$("solveForm").onsubmit = (e) => {
  e.preventDefault();
  const saving = e.submitter?.id === "saveParameters" || !e.submitter;
  if (solving || (!saving && (!workerReady || acquisition.active))) return;
  if (!e.currentTarget.checkValidity()) {
    if (!saving) {
      const invalid = [...e.currentTarget.querySelectorAll("input:invalid")];
      $("fitError").textContent =
        "Check parameters: " +
        invalid
          .map((input) =>
            input.labels[0].textContent.replace(/\s+/g, " ").trim(),
          )
          .join("; ") +
        ".";
      $("fitError").hidden = false;
      return;
    }
    document.querySelector('nav a[href="#parameters"]').click();
    // Advanced fields may be inside a collapsed disclosure.
    e.currentTarget
      .querySelector(":invalid")
      ?.closest("details")
      ?.setAttribute("open", "");
    e.currentTarget.reportValidity();
    return;
  }
  $("fitError").hidden = true;
  if (saving) {
    acquisition.session.geometry = readGeometry();
    acquisition.session.selectedSolver = $("solver").value;
    try {
      localStorage.setItem(
        parameterStorageKey,
        JSON.stringify({
          geometry: acquisition.session.geometry,
          solverId: $("solver").value,
        }),
      );
      $("parameterStatus").textContent = "Parameters saved in this browser";
    } catch {
      $("parameterStatus").textContent =
        "Parameters applied to this tab; browser storage unavailable";
    }
    return;
  }
  const s = acquisition.session,
    selection = s.selection,
    samples = selectSamples(s.samples, selection);
  const geometry = readGeometry();
  s.geometry = geometry;
  s.solverOptions = {};
  s.selectedSolver = $("solver").value;
  solving = true;
  refresh();
  notice("Fitting signal in a background worker…");
  worker.postMessage({
    samples,
    geometry,
    solverId: s.selectedSolver,
    options: s.solverOptions,
  });
};
for (const input of [...geometryKeys.map(geometryInput), $("solver")])
  input.addEventListener("input", () => {
    if (!solving) {
      $("fitError").hidden = true;
      $("parameterStatus").textContent = "Unsaved changes";
      invalidateFit();
      refresh();
    }
  });
function sessionForExport() {
  const s = acquisition.session;
  return {
    ...s,
    geometry: readGeometry(),
    selection: s.selection,
  };
}
function download(text, extension, mime) {
  const url = URL.createObjectURL(new Blob([text], { type: mime })),
    a = document.createElement("a");
  a.href = url;
  a.download = `inertia-${new Date().toISOString().replace(/[:.]/g, "-")}.${extension}`;
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}
$("exportJSON").onclick = () =>
  download(exportJSON(sessionForExport()), "json", "application/json");
$("exportCSV").onclick = () =>
  download(exportCSV(sessionForExport()), "csv", "text/csv");
$("import").onchange = async (e) => {
  const f = e.target.files[0];
  if (!f) return;
  try {
    if (f.size > 32 * 1024 * 1024) throw Error("File exceeds 32 MB");
    const s = importData(await f.text(), f.name);
    acquisition.session = { metadata: {}, warnings: [], selection: null, ...s };
    intervalPending = false;
    acquisition.active = false;
    chart.view = null;
    for (const k of geometryKeys)
      if (Number.isFinite(s.geometry?.[k]))
        geometryInput(k).value = s.geometry[k] / geometryFields[k][1];
    if (s.selectedSolver && solvers[s.selectedSolver])
      $("solver").value = s.selectedSolver;
    $("parameterStatus").textContent = "Imported parameters · not saved";
    invalidateFit();
    notice("Imported raw SI data. Check geometry and interval, then fit.");
    refresh();
  } catch (err) {
    notice("Import failed: " + err.message);
  }
  e.target.value = "";
};
// Presence messages only follow actual UI events; no timer/poll/ping keeps the device awake.
let lastPresence = 0;
for (const event of ["pointerdown", "keydown", "wheel"])
  document.addEventListener(
    event,
    () => {
      if (Date.now() - lastPresence > 1000) {
        lastPresence = Date.now();
        if (connected) send("user_activity");
      }
    },
    { passive: true },
  );
// Keep the full solver module graph resident before the device disconnects.
try {
  worker = new Worker("/worker.js", { type: "module" });
  worker.onmessage = ({ data }) => {
    if (data.type === "ready") {
      workerReady = true;
      refresh();
      return;
    }
    if (data.error) notice(data.error);
    else {
      acquisition.session.fit = data.fit;
      acquisition.session.result = data.result;
      showResult();
      notice("Fit complete. Inspect the orange overlay and diagnostics.");
    }
    solving = false;
    refresh();
  };
  worker.onerror = (e) => {
    workerReady = false;
    solving = false;
    notice("Solver worker unavailable: " + e.message);
    refresh();
  };
} catch (err) {
  notice("Solver worker unavailable: " + err.message);
}
refresh();
connect();
