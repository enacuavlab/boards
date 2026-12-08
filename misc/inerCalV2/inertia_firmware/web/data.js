import { timingWarnings } from "./preprocess.js";
export const FORMAT_VERSION = 1;
export function validateSamples(samples) {
  if (!Array.isArray(samples) || !samples.length || samples.length > 150000)
    throw Error("Expected 1–150,000 samples");
  return samples.map((s, i) => {
    if (
      !Number.isFinite(s.t) ||
      !Number.isFinite(s.omega) ||
      s.t < 0 ||
      (i && s.t <= samples[i - 1].t)
    )
      throw Error(
        "Samples require finite rad/s and strictly increasing seconds",
      );
    return { t: s.t, omega: s.omega };
  });
}
export function exportJSON(session) {
  return JSON.stringify(
    {
      format: "inertia-meter",
      formatVersion: FORMAT_VERSION,
      units: { time: "s", omega: "rad/s" },
      timeReference:
        "Sensor sample index / nominal ODR, relative to acquisition start",
      ...session,
    },
    null,
    2,
  );
}
export function exportCSV(session) {
  const { samples, ...metadata } = session;
  return (
    "# inertia-meter v1; t in seconds from capture start; omega in rad/s\n# metadata=" +
    JSON.stringify(metadata) +
    "\nt_s,omega_rad_s\n" +
    samples.map((s) => `${s.t},${s.omega}`).join("\n") +
    "\n"
  );
}
function normalizedSession(d) {
  const samples = validateSamples(d.samples),
    selection = d.selection ?? null;
  if (
    selection !== null &&
    (!Array.isArray(selection) ||
      selection.length !== 2 ||
      selection.some((v) => !Number.isFinite(v)) ||
      selection[0] < samples[0].t ||
      selection[1] > samples.at(-1).t ||
      selection[1] <= selection[0])
  )
    throw Error("Invalid selected interval");
  if (
    d.warnings !== undefined &&
    (!Array.isArray(d.warnings) ||
      d.warnings.some((w) => typeof w !== "string"))
  )
    throw Error("Invalid warnings");
  return {
    ...d,
    samples,
    selection,
    warnings: [...new Set([...(d.warnings ?? []), ...timingWarnings(samples)])],
    metadata: d.metadata && typeof d.metadata === "object" ? d.metadata : {},
  };
}
export function importData(text, name) {
  if (text.length > 32 * 1024 * 1024) throw Error("File exceeds 32 MB");
  if (name.toLowerCase().endsWith(".json")) {
    const d = JSON.parse(text);
    if (
      d.format !== "inertia-meter" ||
      d.formatVersion !== FORMAT_VERSION ||
      d.units?.time !== "s" ||
      d.units?.omega !== "rad/s"
    )
      throw Error("Unsupported JSON format or units");
    return normalizedSession(d);
  }
  const lines = text.replace(/^\uFEFF/, "").split(/\r?\n/),
    samples = [];
  let metadata = {},
    header = false;
  for (const line of lines) {
    const s = line.trim();
    if (!s) continue;
    if (s.startsWith("# metadata=")) {
      metadata = JSON.parse(s.slice(11));
      continue;
    }
    if (s.startsWith("#")) continue;
    if (!header) {
      if (s !== "t_s,omega_rad_s")
        throw Error("CSV header must be t_s,omega_rad_s (SI units)");
      header = true;
      continue;
    }
    const fields = s.split(",");
    if (fields.length !== 2 || fields.some((v) => !v.trim()))
      throw Error("Invalid CSV row");
    samples.push({ t: Number(fields[0]), omega: Number(fields[1]) });
  }
  if (!header) throw Error("Missing CSV header");
  return normalizedSession({ ...metadata, samples });
}
// Why an acquisition ended, in words a user can act on.
const stopReasons = {
  manual: "Stopped by user",
  connection_lost: "Connection to the device lost",
  client_disconnected: "The recording browser disconnected",
  device_sleep: "Device went to sleep",
  transport_failed: "Network send failed; later samples were not delivered",
  stop_flush_timeout: "Network too slow; the last samples were not delivered",
  fifo_overflow: "Sensor FIFO overflowed: samples were lost, the recording ends there",
  sample_buffer_overflow:
    "Device buffer full: the WiFi link was too slow for this sample rate. Move closer or lower the sample rate",
  sample_timeout: "The sensor stopped producing samples",
  imu_io: "Sensor communication failed: check the IMU wiring",
  invalid_stream: "Invalid data received from the device",
  wake_button: "Device put to sleep with the button",
  battery_critical: "Battery critically low: the device went to sleep",
  inactivity: "Device went to sleep after inactivity",
  sta_timeout: "WiFi network unreachable: the device went to sleep",
  wifi_reset: "WiFi reset with the CONFIG button",
};
export function describeStop(reason, message) {
  return stopReasons[reason] ?? message ?? reason;
}
// A batch normally arrives every 100 ms. A longer silence means the WiFi link
// to this computer is holding data back (typically the computer's WiFi power
// saving); the device keeps recording and the samples arrive later.
export const DeliveryStallS = 1.5;
export class Acquisition {
  constructor(clock = () => performance.now()) {
    this.clock = clock;
    this.session = { samples: [], metadata: {}, warnings: [], selection: null };
    this.active = false;
    this.stopping = false;
    this.sequence = 0;
    this.index = 0;
    this.backlog = 0;
  }
  start(metadata) {
    if (
      metadata.protocolVersion !== 1 ||
      !Number.isFinite(metadata.sampleRateHz) ||
      metadata.sampleRateHz <= 0 ||
      typeof metadata.acquisitionId !== "string"
    )
      throw Error("Invalid acquisition metadata");
    this.session = { samples: [], metadata, warnings: [], selection: null };
    this.active = true;
    this.stopping = false;
    this.sequence = this.index = this.backlog = 0;
    this.measuredRateHz = null;
    this.lastDeliveryAt = this.clock();
    this.stalls = 0;
    this.longestStallS = 0;
  }
  // Silence on the link since the last batch, and stalls seen so far.
  deliveryStatus() {
    const silentS = (this.clock() - this.lastDeliveryAt) / 1000;
    return {
      stalledS: this.active && silentS >= DeliveryStallS ? silentS : 0,
      stalls: this.stalls,
      longestStallS: this.longestStallS,
    };
  }
  // Device-side samples not yet delivered, in seconds and buffer fraction.
  backlogStatus() {
    const { sampleRateHz, sampleBufferCapacity } = this.session.metadata;
    return {
      samples: this.backlog,
      seconds: this.backlog / sampleRateHz,
      fraction: sampleBufferCapacity ? this.backlog / sampleBufferCapacity : 0,
    };
  }
  receive(frame) {
    if (
      !this.active ||
      frame.acquisitionId !== this.session.metadata.acquisitionId
    )
      throw Error("Unexpected acquisition identifier");
    if (
      !Number.isInteger(frame.sequence) ||
      frame.sequence < 0 ||
      !Number.isInteger(frame.firstIndex) ||
      frame.firstIndex < 0 ||
      !Array.isArray(frame.omega) ||
      frame.omega.length > 128 ||
      frame.omega.some((v) => !Number.isFinite(v))
    )
      throw Error("Invalid sample batch");
    if (frame.sequence < this.sequence || frame.firstIndex < this.index)
      throw Error("Duplicate or reordered samples");
    if (this.session.samples.length + frame.omega.length > 150000)
      throw Error("Browser buffer limit (150,000 samples)");
    if (frame.sequence !== this.sequence || frame.firstIndex !== this.index)
      this.warn("Missing sample batches / sequence discontinuity");
    const now = this.clock(),
      silentS = (now - this.lastDeliveryAt) / 1000;
    if (silentS >= DeliveryStallS) {
      this.stalls++;
      this.longestStallS = Math.max(this.longestStallS, silentS);
    }
    this.lastDeliveryAt = now;
    const rate = this.session.metadata.sampleRateHz;
    for (let i = 0; i < frame.omega.length; i++)
      this.session.samples.push({
        t: (frame.firstIndex + i) / rate,
        omega: frame.omega[i],
      });
    this.sequence = frame.sequence + 1;
    this.index = frame.firstIndex + frame.omega.length;
    if (frame.measuredRateHz > 0) this.measuredRateHz = frame.measuredRateHz;
    if (Number.isInteger(frame.bufferedSamples) && frame.bufferedSamples >= 0)
      this.backlog = frame.bufferedSamples;
    if (frame.saturatedSamples) this.warn("Gyroscope saturation detected");
  }
  // The sensor's real output rate deviates from nominal by a few percent; the
  // device measures it against its crystal. Re-time with it once, at stop.
  applyTimeBase(measuredRateHz) {
    const metadata = this.session.metadata,
      nominal = metadata.sampleRateHz;
    if (metadata.timeBase || !this.session.samples.length) return;
    if (
      !Number.isFinite(measuredRateHz) ||
      Math.abs(measuredRateHz / nominal - 1) > 0.1
    ) {
      metadata.timeBase = { rateHz: nominal, source: "nominal" };
      this.warn(
        "Sensor rate not measured: time base is nominal (may be off by ~2 %)",
      );
      return;
    }
    for (const s of this.session.samples)
      s.t = Math.round(s.t * nominal) / measuredRateHz;
    metadata.timeBase = {
      rateHz: measuredRateHz,
      nominalRateHz: nominal,
      source: "measured against the device crystal",
    };
  }
  warn(message) {
    if (!this.session.warnings.includes(message))
      this.session.warnings.push(message);
  }
  stop(reason, message, measuredRateHz) {
    const wasActive = this.active;
    this.active = this.stopping = false;
    this.backlog = 0;
    if (wasActive) this.applyTimeBase(measuredRateHz ?? this.measuredRateHz);
    if (reason !== "manual")
      this.warn(
        `Acquisition interrupted: ${reason} (${describeStop(reason, message)})`,
      );
  }
}
