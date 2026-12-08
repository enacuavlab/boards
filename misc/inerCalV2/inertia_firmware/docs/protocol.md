# Protocol v1

HTTP serves every asset from flash on port 80. JSON WebSocket messages use port 81, path `/`. Each device message contains `protocolVersion: 1`; clients verify the version in initial status/acquisition metadata. Commands are at most 1536 bytes; malformed JSON, invalid parameters, incompatible operations and ownership violations produce `{type:"error", code, message}`. The WebSocket library itself bounds incoming frames at 15 KiB and concurrent clients at five. Application buffers are bounded; firmware keeps no acquisition history.

## Commands

| `type` | Additional fields / behavior |
| --- | --- |
| `get_status` | No activity credit |
| `user_activity` | Explicit real interaction; resets inactivity |
| `start_acquisition` | Uses persisted rate/range; requires gyro and mounted vertical calibration; caller owns stream |
| `stop_acquisition` | Owner only; normal stop reason `manual`. The device freezes sampling at once, sends `acquisition_stopping`, delivers the samples already recorded, then sends `acquisition_stopped` |
| `start_calibration` | `kind`: `quick`, `six_face`, or `vertical`; optional `calibratedAt`: browser UTC ISO timestamp |
| `calibration_face` | Owner acknowledges position of currently requested face, then capture begins |
| `cancel_calibration` | Owner only; keeps prior calibration |
| `save_settings` | Numeric `sampleRateHz` (52/104/208), `gyroRangeDps` (250/500/1000/2000), `batteryDividerRatio` (1–10); idle only |
| `save_wifi` | `ssid`: 1–32 UTF-8 bytes; `password`: WPA2 passphrase 8–63 bytes; idle only. Credentials are never echoed in status or acquisition exports. |

Changing sample rate/range uses `save_settings` before starting acquisition. Hardware CONFIG cancels the current operation and clears WiFi only. No short-press action is defined.

## Events

- `device_status`: operation state, network mode/SSID/connection/IP, battery voltage/indicative percent/LOW, sample rate and gyro range, divider, firmware/protocol versions, current calibration and last instrument alert. `state` is `idle`, `calibrating`, `acquiring`, `stopping` (acquisition stopped, recorded samples still being delivered) or `sleeping`; `alert` is the last instrument fault message. Diagnostics include `uptimeMs`, `freeHeapBytes`, `loopStackFreeBytes` and `sensorStackFreeBytes` (minimum free stack observed for the loop and sensor tasks, bytes), `fifoBurstRead` (multi-frame FIFO reads proven at boot; otherwise word reads), `sampleBufferCapacity`, `sampleBufferUsed`, `sampleBufferHighWater` (device sample ring, samples), `maxSensorServiceGapMs`, `measuredRateHz` (see below) and, when non-zero, `sensorEventsDropped`. Sent on connection, changes and every 2 s (no user activity credit).
- `imu_reading`: live snapshot for the Calibration section, normally up to 5 Hz (1 Hz during acquisition), broadcast to connected clients without activity credit. `{valid:true, gyroRadS:[x,y,z], accelMps2:[x,y,z], saturated, sampleAgeMs}` contains sensor-frame SI values after saved gyro bias / accelerometer offset and gain corrections. `{valid:false, reason}` signals an unavailable preview. When a saved vertical is valid, `gyroVerticalRadS` and `accelVerticalMps2` give the dot products of these corrected vectors with that unit axis (acceleration includes gravity). These fields are omitted until vertical calibration is valid. These snapshots never enter the acquisition buffer or exports. Idle preview starts/stops with WebSocket presence; calibration/acquisition snapshots reuse FIFO reads.
- `acquisition_started`: unique `acquisitionId`, `sampleRateHz`, `gyroRangeDps`, `firmwareVersion`, `units:{time:"s",omega:"rad/s"}`, time-base description, `sampleBufferCapacity`, `calibrationMode` and complete applicable calibration snapshot.
- `samples`: acquisition owner only; `{acquisitionId, sequence, firstIndex, omega:[...], saturatedSamples, bufferedSamples, measuredRateHz?}`. `sequence` starts at zero; `firstIndex` refers to the first element, starts at zero and advances by the number of samples. Batch size is 1–128 (larger batches only while catching up). A dedicated sensor task samples into a device ring of `sampleBufferCapacity` samples (8192: ~39 s at 208 Hz) independently of the network. Batches normally go out once per 100 ms (10 Hz). When a full batch is waiting (after a WiFi stall), batches go every 20 ms until the backlog is gone; during a stop flush, every 10 ms. `bufferedSamples` is the device backlog left after this batch: the delivery lag, not data loss. `firstIndex` and `sequence` advance only on successfully sent batches; an unsent batch stays in the ring. For element `j`, `t=(firstIndex+j)/sampleRateHz` **seconds**, omega is **rad/s**. Saturation count is cumulative. Transport arrival time has no physical meaning. A gap/reordering is explicit client damage; device FIFO overflow stops the stream instead of inventing timestamps after lost sensor data.
- `acquisition_stopping`: owner only; `{acquisitionId, reason, pendingSamples}`. Sampling has stopped; `pendingSamples` recorded samples are about to be delivered as ordinary `samples` batches.
- `acquisition_stopped`: ID, `reason`, optional human-readable `message`, `capturedSamples`, `emittedSamples`, `unsentSamples`, `saturatedSamples`, `incomplete`, `durationS` (captured duration at the nominal rate), `measuredRateHz`, `maxSensorServiceGapMs`, `sampleBufferCapacity`, `sampleBufferHighWater`, `lastSampleAgeMs`. Only `manual` with nothing unsent is a normal complete stop. Reasons: `manual`, `client_disconnected`, `transport_failed`, `stop_flush_timeout` (flush exceeded 8 s), sensor faults `fifo_overflow`, `sample_buffer_overflow`, `sample_timeout`, `imu_io`, and sleep/reset causes `wake_button`, `battery_critical`, `inactivity`, `sta_timeout`, `wifi_reset`. A sensor fault raised just before a manual stop takes precedence. Samples recorded before a sensor fault or a sleep/reset request are still delivered (sleep/reset flushes for at most 1 s). After a disconnect or a send failure nothing more is sent. Count mismatch, saturation and unexpected disconnect remain visible browser warnings.
- `calibration_progress`: `kind`, face index (0–5 = +X, −X, +Y, −Y, +Z, −Z upwards), `waitingForFace`, window `fraction` (0–1; zero while waiting), `overallFraction`, `collectedSamples`, `targetSamples`, and nominal-window `remainingS`. Mounted-vertical progress also includes `message`. Its target is fixed at 5 s and never extends automatically; an unreliable average fails at the end of that window. Gyro oscillations are accepted. Progress is sent every 250 ms, independently of the device-status timer. Only the owner receives progress.
- `calibration_result`: `kind`, `success`, `cancelled`, `message`; new status follows. Cancellation is accepted from the owner during face positioning or sampling, including immediately after a start command (WebSocket commands are ordered), and does not commit the candidate calibration.
- `wifi_saved`: sent before STA transition. Client will disconnect; join the configured network.
- `sleeping`: `reason`, sent before shutdown if possible.
- `error`: structured code/message; no silent success. Errors include missing calibration, busy, wrong owner, invalid input, sensor IO/alignment/timeout, motion and overflow.

A peer disconnect/heartbeat timeout cancels its acquisition/calibration. Partial data remains in the browser and is marked interrupted. There is no replay protocol. Reconnection does not combine streams or keep the instrument awake.

## Acquisition files v1

JSON uses `format:"inertia-meter"`, `formatVersion:1`, `units:{time:"s",omega:"rad/s"}`. `samples` is the immutable raw array of `{t,omega}` (seconds from start, rad/s). Other fields: `metadata` (device acquisition/calibration context), `warnings`, `stop`, `geometry` (SI values with `sigma*` standard uncertainties), `selection` (two seconds values or null = all), `selectedSolver`, `solverOptions`, `fit` (with solver ID/version/options, parameters/covariance/diagnostics/fitted curve), and `result` (inertia/natural period/uncertainty).

CSV is UTF-8:

```csv
# inertia-meter v1; t in seconds from capture start; omega in rad/s
# metadata={...all session fields except raw samples...}
t_s,omega_rad_s
0,0.1
0.009615384615384616,0.102
```

The metadata line is optional. The `t_s,omega_rad_s` header is required. Decimal separator is a dot. Imports reject malformed rows, nonfinite values, duplicate/decreasing timestamps and unsupported JSON units/version. Without geometry metadata, fill in the required SI inputs. Imports preserve raw samples and selection; the UI requests a fresh solve to validate results with the current algorithm. A fit is always derived from a subset/copy; it cannot replace the raw signal. Gap warnings persist in exported files.

The `sample_timeout` watchdog expires after more than 1000 ms without a successful sample read only when the FIFO is empty. The sensor task drains the 512-word LSM6DSL FIFO independently of network work, so a slow network fills the device ring (`sample_buffer_overflow` when full), not the sensor FIFO. Timestamps remain sample-index based. FIFO overflow and IO/alignment failures still take precedence and stop acquisition explicitly. `maxSensorServiceGapMs` measures the longest interval between two sensor-task FIFO services.

A `get_status` request also resends the latest IMU snapshot if a sample has been read within the past second; `sampleAgeMs` preserves its age and this explicit refresh can bypass the normal 5 Hz throttle. `device_status.lastSampleAgeMs` is included once a current sensor sample is available. Configuration invalidates the old snapshot until new data arrives. The browser requests a refresh after a 3 s live-reading pause, marks readings stale after 5 s, and restarts an idle connection if all messages stop for more than 8 s. Background tabs suppress freshness alarms; returning gives a 3 s grace and requests a fresh status/snapshot. Active acquisition/calibration is never automatically restarted by this watchdog.

## Sensor time base

The LSM6DSL output data rate comes from its internal oscillator, not from a crystal. One device measured 53.16 / 106.33 / 212.65 Hz for nominal 52 / 104 / 208 Hz (+2.2 %), which would lengthen every measured period by 2.2 % and inertia (∝ T²) by about 4.5 %. The sensor task therefore fits a least-squares line of FIFO frames produced against the ESP32 crystal clock at every FIFO service. `measuredRateHz` appears once the fit spans 2 s, and its precision is about 0.02 % after 20 s. It is reset on every sensor configuration.

Samples stream with `t = index / sampleRateHz` (nominal). When the acquisition stops, the browser re-times the whole recording once with the latest measured rate, `t = index / measuredRateHz`. It records `metadata.timeBase = {rateHz, nominalRateHz, source}` in the session and its exports. Without a measurement, or with one more than 10 % from nominal, it keeps the nominal time base, records `timeBase.source: "nominal"` and adds a warning.
