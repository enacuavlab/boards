# Inertia Meter

PlatformIO / Arduino firmware for the Seeed XIAO ESP32-C3 and LSM6DSL, with an embedded, offline browser application. Implements the V1 symmetric bifilar-pendulum workflow in `inertia_meter_specs.md`. Inertia and signal fitting run exclusively in the browser.

## Build and flash

Install PlatformIO, then run:

```sh
pio run
pio run --target upload
```

The platform and libraries are pinned in `platformio.ini`. Firmware 1.0.1 fixes the `loopTask` stack overflow when starting calibration: command, acquisition-metadata and status JSON documents now allocate their bounded buffers on the heap, reducing nested command/status stack frames from 6592 to 592 bytes in the pinned RISC-V build. `scripts/embed_web.py` gzips all assets from `web/` into a generated flash header before compilation. No filesystem image, CDN, npm build, or separate filesystem upload is needed. The default application partition fits the firmware and assets; the build reports flash/RAM usage. USB serial is the board's USB CDC, leaving GPIO21 available for LED2.

For development, serve `web/` with a static HTTP server. Acquisition needs the device's HTTP origin and WebSocket endpoint on port 81. The automated browser test supplies a mock device instead.

## Wiring and first use

| GPIO | Connection |
| --- | --- |
| 3 / D1 | WAKE button to ground |
| 4 / D2 | Battery ADC, external nominal 2:1 divider |
| 5 / D3 | LSM6DSL **INT1** FIFO watermark |
| 6 / D4 | I²C SDA |
| 7 / D5 | I²C SCL |
| 21 / D6 | LED2, system / WiFi status, **active LOW** |
| 20 / D7 | CONFIG button to ground |
| 10 / D10 | LED1, battery alarm, **active LOW** |

Power the LSM6DSL at 3.3 V, with I²C pull-ups to 3.3 V and a common ground. Addresses 0x6A and 0x6B are probed, and WHO_AM_I must be 0x6A. Buttons default to active LOW with internal pull-ups. Confirm the actual assembly; `include/config.h` exposes the polarity and timing constants. A physical pull-up on WAKE is recommended for reliable deep-sleep wake behavior.

1. Join the **open** `Inertia-XXXXXX` access point (suffix from chip MAC).
2. Accept the "Sign in to network" prompt, or open **http://4.3.2.1/** or `http://inertia.local/` where mDNS works.
3. Run quick calibration while perfectly still, or the guided six-face procedure. Face labels refer to **sensor axes**, so mark corresponding enclosure faces using the sensor's actual mounting orientation.
4. Mount the instrument rigidly on the suspended assembly. Run mounted-vertical calibration, then excite small torsional oscillations.
5. Start and stop acquisition. Enter total oscillating mass (including instrument/fixtures), total wire separation, and wire length, in SI units. Fit all data or select an interval. Export before closing/reloading the tab.

The default AP permits anyone within range to operate the device. Configure a WPA2 SSID/passphrase under WiFi / device if desired. Credentials persist. STA has a 30 s connection deadline and sleeps on failure, without AP fallback. After changing networks, join the selected network and reopen `inertia.local` or its router-assigned IP. mDNS/captive portals depend on client support; direct IP access remains available.

To recover networking: press WAKE, then hold CONFIG for 2 s. CONFIG resets **only** the `wifi` NVS namespace, preserving instrument settings and calibrations. CONFIG held during boot also works. WAKE held at boot must be released before a new long press can request sleep.

### Computer WiFi power saving

If the live plot freezes for several seconds during a recording and then catches up all at once, the computer's WiFi power saving is holding the data back. The page then shows "no data for N s: WiFi link stalled". Nothing is lost: the device keeps recording and the samples arrive late. Phones are usually unaffected. On one laptop (Realtek RTL8852BE, Linux) replies took up to 6 s with power saving on and under 15 ms with it off. Requesting data more often does not help, so turn power saving off on the computer:

- **Linux (NetworkManager):** affects only the device's network. Replace `Inertia-XXXXXX` with the network name.
  ```sh
  nmcli connection modify Inertia-XXXXXX 802-11-wireless.powersave 2
  nmcli connection up Inertia-XXXXXX
  ```
  `iw dev <wifi-interface> get power_save` should now print `off`. Undo with `802-11-wireless.powersave 0`.
- **Windows:** in Device Manager, open the WiFi adapter's properties. Under **Power Management**, untick "Allow the computer to turn off this device to save power". Under **Advanced**, set any power-saving property (for example "MIMO Power Save Mode" or "Roaming/Power Saving") to its no-power-saving value, or "Maximum Performance". While plugged in, the battery mode "Best performance" also helps.
- **macOS:** there is no user setting for WiFi power saving; not observed on this project so far.

## Operation and implementation choices

- States: idle, calibrating, acquiring, sleeping. One WebSocket owns an acquisition or calibration. Other clients receive status; conflicting operations return structured errors. Disconnecting the owner stops the operation. WebSocket heartbeat detects an unreachable peer (up to roughly 21 s); no samples are stored persistently on the ESP32.
- LED2 (GPIO21): 4 Hz with no WebSocket client or no network; 1 Hz with a connected WebSocket client. LED1 (GPIO10): LOW battery alarm. Both use `LOW=on`, `HIGH=off`, including output initialization and held-HIGH sleep state. These roles are swapped from the original specification at the user's request.
- WAKE long press: 2 s, 35 ms debounce. Sleep waits for a debounced release before enabling level-triggered GPIO3 wake, preventing immediate wake loops. A held WAKE intentionally delays sleep until released. No IMU/timer wake source is enabled.
- Inactivity: 300 s from actual UI/button interaction; no ping, connection, status or IMU-motion activity credit. Acquisition has a minimum 120 s grace. Calibration is protected for its bounded **120 s total deadline**, including face positioning, then cancelled if unfinished. A subsequent user interaction restarts the full inactivity interval.
- Battery: calibrated `analogReadMilliVolts`, 11 dB attenuation, nine ADC readings with the two highest/lowest discarded, then EMA smoothing for display. Protection uses the trimmed mean: LOW at ≤3.4 V, clears at ≥3.5 V; CRITICAL at ≤3.0 V continuously for 5 s. This avoids display filtering delaying protection at an exact threshold. Divider factor persists (default 2.0). Percentage uses an indicative piecewise LiPo curve.
- IMU: ±2 g accelerometer; configurable ±250/500/1000/2000 dps gyro; 52/104/208 Hz, default 104. Equal accelerometer/gyro ODR, FIFO no decimation, continuous mode, 96-word watermark on INT1. The ISR only sets a flag; a 20 ms fallback also drains the FIFO. Reads process up to 32 six-word frames per loop. Acquisition transmission is capped at one WebSocket sample batch per 100 ms (10 Hz), independently of sensor ODR; batches normally contain 5–6 / 10–11 / 20–21 samples at 52 / 104 / 208 Hz. A bounded 32-sample RAM batch pauses draining when full while the hardware FIFO retains subsequent samples. Stop flushes the final partial batch before reporting emitted counts; a failed flush marks a manual stop incomplete. Overrun, pattern misalignment, I²C failure or sample timeout stops acquisition explicitly. The 1 s sample watchdog only expires with an empty FIFO: a delayed main-loop read drains buffered data instead of falsely reporting `sample_timeout`. Sensor servicing runs before and after network work. The loop still uses synchronous networking, so sufficiently long stalls can cause a real FIFO overflow. Status/stop messages report `maxSensorServiceGapMs`; stop messages also include `lastSampleAgeMs`, and sensor failures print timing/FIFO details over USB serial. Raw sensor saturation is counted and reported.
- Time: sample index divided by configured sensor ODR, **not network arrival time**. This is a regular capture-time base using the nominal hardware clock; the clock's actual frequency tolerance is not calibrated or included in statistical uncertainty.
- Live IMU readout: the first Calibration section displays X/Y/Z gyro (rad/s) and accelerometer (m/s²), with saved bias/offset/scale corrections applied when available. Snapshots broadcast at up to 5 Hz, separate from acquisition samples. In idle, the sensor runs only while a WebSocket client is connected; calibration/acquisition reuse their existing FIFO reads. Preview messages do not reset inactivity. Disconnect, missing sensor, stale data or read failures clear the values. After a 3 s live-reading pause the browser requests a fresh status/snapshot; stale readings clear after 5 s, with grace after returning from a background tab. If all device traffic stalls for >8 s while idle, the browser reconnects automatically; active recording/calibration is never automatically restarted.
- Calibration controls: instructions use collapsed native disclosure sections. Starting shows immediate feedback and enables Cancel before the device acknowledgement, while positioning a face, and while collecting samples. The inline panel shows face/window progress, sample count, time remaining, retry guidance and confirmed outcomes. Cancellation preserves the prior saved calibration; another connection's calibration cannot be cancelled from this tab. Measurement and connection instructions also start collapsed.
- Calibration: quick averages 3 s; each six-face capture 3 s. Motion detection for these stationary captures uses only full-window variance: the sum of XYZ gyro variances must be ≤0.00008 (rad/s)² and the sum of XYZ acceleration variances ≤0.025 (m/s²)². There are no raw-rate, mean-rate or first-sample motion gates, so constant bias does not falsely reject a still sensor. Variance is evaluated after 3 s; failures preserve saved calibration and appear beside the calibration buttons. Six-face orientation/span and sensor data validity checks still apply. Mounted vertical is separate: it averages calibrated acceleration for a fixed **5 s**, then normalizes the mean. There is no automatic extension. Gyro oscillation does not reject it or alter the saved gyro bias. Quality gates allow small residual swings while rejecting gross drift: mean-vector disagreement between the two half-windows ≤0.12 g, gravity-like mean magnitude (0.9–1.1 g), and dynamic acceleration RMS ≤0.20 g. These are practical rejection limits, not an accuracy guarantee; slow oscillations may not fully cancel in five seconds. Persistent drift, excessive dynamics or saturation fail explicitly; no previous calibration is replaced before full success. Averaging suppresses oscillatory acceleration but cannot remove steady acceleration or arbitrary changes in mounting. Keep residual motion small and avoid large sideways swings/handling. Six-face can retry a rejected face, estimates each axis from opposite ±g references and averages gyro bias over all faces; success invalidates the old vertical. Browser UTC calibration time is informational, not an instrument RTC timestamp.
- Persistence: a versioned instrument blob in `instrument` NVS, separate from one versioned WiFi credential blob. Each new calibration is committed with one atomic NVS blob write only after success. Unknown instrument versions/invalid settings revert to defaults.
- Sleep: explicit stop/cancel notification, IMU accelerometer/gyro power-down, LED off, HTTP/WebSocket/DNS/mDNS shutdown and WiFi off; GPIO3 wake only. GPIO holds preserve LED state.

## Source boundaries

- `include/model.h`: SI settings/sample types, no hardware dependencies.
- `include/imu.h`: checked LSM6DSL register/FIFO access.
- `include/calibration.h`: pure calibration accumulation, validation and candidate results.
- `include/settings.h`: versioned NVS persistence with separate network reset.
- `include/power.h`: pure battery protection and inactivity policy.
- `include/transport.h`, `src/transport.cpp`: network lifecycle, offline asset hosting and WebSocket delivery.
- `src/main.cpp`: hardware/state orchestration and command dispatch; no fitting or inertia calculation.
- `web/data.js`: browser RAM acquisition, sequencing, strict file parsing/export; no storage APIs.
- `web/chart.js`: raw/fit canvas, drag selection, pan, wheel/pinch zoom.
- `web/preprocess.js`: explicit range selection and capture timing diagnostics.
- `web/solver.js`: pure damped-sinusoid NLLS, independent of geometry, DOM and transport.
- `web/physics.js`: natural-frequency correction, inertia, joint-covariance uncertainty propagation.
- `web/registry.js`: common solver registry. Add a solver conforming to the existing fit contract here; collection and UI need no edits.
- `web/worker.js`: solver/physics work outside the UI thread. Loaded once at page startup and retained so fitting still works with the device asleep. Wait for page assets to load before disconnecting.
- `web/layout.js`: Calibration-first mobile tabs below 960 px and desktop tiles, with Parameters before Measure, reusing the same sections with no framework or duplicated state. Wire dimensions and their uncertainties are entered in centimetres; calculations and exports retain SI units. The Fit button in Measure submits the separate Parameters form and shows missing/invalid-parameter errors beside the button. The chart previews interval highlights during dragging and shows a vertical hover cursor. Save parameters explicitly stores geometry, uncertainties and solver choice in this browser for restoration on reload; acquisition data stays in RAM. A sticky status bar shows connection, battery voltage/estimated charge and calibration status across tabs. Sensor warnings appear beside the live values only when needed. Tabs support arrow keys and Home/End.
- `web/app.js`: UI/controller only. Raw samples are never overwritten by fitting/selection. No filtering is applied implicitly.

The default solver initializes frequency/decay with a coarse variable-projection search, then fits five parameters with damped Gauss–Newton / Levenberg–Marquardt. The internal basis is `exp(-λt)(C cos(ωt)+S sin(ωt))+b`, exactly equivalent to the specified sine/phase model. It rejects constant/nonfinite/unordered data, sample gaps, fewer than two cycles, low-quality/unstable fits and parameter-bound solutions. The initialization search is bounded to 8192 frequency intervals; exceptionally long selections require a shorter interval or narrower solver frequency bounds. It retains the joint frequency/damping covariance. Singular covariance or zero damping at the boundary produces **unavailable** uncertainty, with a reason. Its Gaussian residual-noise model does not account for colored noise or systematic mechanical/sensor errors.

## Protocol and files

See [docs/protocol.md](docs/protocol.md). All acquisition data remains in browser RAM (maximum 150,000 samples); when the bound is reached the client explicitly stops acquisition and reports the limitation. Files above 32 MB are rejected. Existing data remains accessible after disconnect/sleep while the tab stays open. Reloading without a working device may lose both unsaved data and the hosted application.

## Validation

```sh
npm test                       # Node 20+; no npm dependencies required
scripts/test_native.sh         # g++ C++17: stationary/moving calibration and power policies
pio run                        # XIAO ESP32-C3 build + automatic stack-frame budget check
```

The build enables `-fstack-usage`; `scripts/check_stack_usage.py` checks the compiler reports after linking. It rejects oversized command/status/completion/sensor frames rather than relying on increasing the 8 KiB loop-task stack. These are individual frame budgets, not a full call-graph proof. Device status also exposes `loopStackFreeBytes` (runtime minimum free stack), `freeHeapBytes`, and `uptimeMs` for hardware diagnosis.

Optional browser integration test (Playwright installed in your development environment):

```sh
PLAYWRIGHT_MODULE=/absolute/path/to/playwright/index.mjs node tests/browser.mjs
```

It uses a temporary loopback HTTP server and a simulated WebSocket device, then disables networking to test live batches, selection, repeated offline solving, JSON export/import, worker operation, and desktop/mobile layout. It does **not** simulate the actual I²C sensor or prove hardware wake/power consumption.

Before accepting the assembled instrument, perform the unchecked bench scenarios in [docs/hardware-validation.md](docs/hardware-validation.md). No hardware flashing or bench measurements were performed during implementation.

Primary hardware references: [Seeed XIAO pinout](https://wiki.seeedstudio.com/XIAO_ESP32C3_Getting_Started/), [ST LSM6DSL datasheet](https://www.st.com/resource/en/datasheet/lsm6dsl.pdf), [Espressif C3 sleep modes](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c3/api-reference/system/sleep_modes.html). The pinned Arduino core's ESP-IDF headers determine the GPIO wake/hold API used here.
