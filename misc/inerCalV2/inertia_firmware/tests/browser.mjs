// Optional integration check: PLAYWRIGHT_MODULE=/path/to/playwright/index.mjs node tests/browser.mjs
import { createServer } from "node:http";
import { readFile } from "node:fs/promises";
import { extname, resolve } from "node:path";
import assert from "node:assert/strict";
const { chromium } = await import(
  process.env.PLAYWRIGHT_MODULE ?? "playwright"
);
const server = createServer(async (req, res) => {
  try {
    const path = req.url === "/" ? "/index.html" : req.url;
    if (!/^\/[a-zA-Z0-9.-]+$/.test(path)) throw Error();
    const data = await readFile(resolve("web", "." + path));
    res.setHeader(
      "Content-Type",
      { ".js": "text/javascript", ".html": "text/html", ".css": "text/css" }[
        extname(path)
      ] ?? "text/plain",
    );
    res.end(data);
  } catch {
    res.writeHead(404);
    res.end();
  }
});
await new Promise((r) => server.listen(0, "127.0.0.1", r));
const browser = await chromium.launch({ headless: true });
try {
  const context = await browser.newContext({
      viewport: { width: 1200, height: 900 },
    }),
    page = await context.newPage(),
    errors = [];
  page.on("pageerror", (e) => errors.push(e.message));
  await page.addInitScript(() => {
    const status = (state) => ({
      type: "device_status",
      protocolVersion: 1,
      state,
      firmwareVersion: "test",
      networkMode: "AP",
      ssid: "Inertia-test",
      ip: "192.168.4.1",
      connected: true,
      imuReady: true,
      batteryV: 3.9,
      batteryPercent: 60,
      sampleRateHz: 104,
      gyroRangeDps: 250,
      batteryDividerRatio: 2,
      calibration: { gyroValid: true, accelValid: true, verticalValid: true },
    });
    window.mockStatus = status;
    window.mockCommands = [];
    class MockWebSocket {
      static OPEN = 1;
      constructor() {
        window.mockSocket = this;
        this.readyState = 1;
        setTimeout(() => {
          this.onopen?.();
          this.deliver(status("idle"));
          this.deliver({
            type: "imu_reading",
            valid: true,
            gyroRadS: [0.012, -0.023, 0.034],
            accelMps2: [0.1, -0.2, 9.80665],
            gyroVerticalRadS: -0.023,
            accelVerticalMps2: -0.2,
            saturated: false,
          });
        }, 0);
      }
      deliver(d) {
        this.onmessage?.({ data: JSON.stringify(d) });
      }
      send(text) {
        const d = JSON.parse(text);
        window.mockCommands.push(d);
        if (d.type === "start_acquisition")
          setTimeout(() => {
            this.deliver({
              type: "acquisition_started",
              protocolVersion: 1,
              acquisitionId: "test",
              sampleRateHz: 104,
            });
            this.deliver(status("acquiring"));
            const samples = Array.from(
              { length: 1248 },
              (_, i) =>
                0.4 *
                  Math.exp((-0.08 * i) / 104) *
                  Math.sin((2 * Math.PI * 0.8 * i) / 104 + 0.7) +
                0.018,
            );
            for (let i = 0; i < samples.length; i += 32)
              this.deliver({
                type: "samples",
                acquisitionId: "test",
                sequence: i / 32,
                firstIndex: i,
                omega: samples.slice(i, i + 32),
              });
          }, 0);
        if (d.type === "stop_acquisition")
          setTimeout(() => {
            this.deliver({
              type: "acquisition_stopped",
              acquisitionId: "test",
              reason: "manual",
              emittedSamples: 1248,
              saturatedSamples: 0,
            });
            this.deliver(status("idle"));
          }, 0);
      }
      close() {
        this.readyState = 3;
        this.onclose?.();
      }
    }
    window.WebSocket = MockWebSocket;
  });
  await page.goto(`http://127.0.0.1:${server.address().port}/`);
  await page.waitForFunction(
    () => document.getElementById("gyroX").textContent === "0.012",
  );
  assert.equal(
    await page.locator("nav a").first().textContent(),
    "Calibration",
  );
  assert.equal(
    await page.locator("main > section").first().getAttribute("id"),
    "calibration",
  );
  assert.equal(
    await page.locator("#statusBar #battery").textContent(),
    "Battery 3.90 V · ~60%",
  );
  assert.equal(await page.locator("#imuReadingWarning").isHidden(), true);
  assert.equal(await page.locator("#device #battery").count(), 0);
  assert.equal(await page.locator("#gyroY").textContent(), "-0.023");
  assert.equal(await page.locator("#accelZ").textContent(), "9.807");
  assert.equal(await page.locator("#gyroVertical").textContent(), "-0.023");
  assert.equal(await page.locator("#accelVertical").textContent(), "-0.200");
  await page.evaluate(() =>
    window.mockSocket.deliver({
      type: "imu_reading",
      valid: false,
      reason: "IMU unavailable",
    }),
  );
  assert.equal(await page.locator("#gyroX").textContent(), "—");
  assert.equal(await page.locator("#gyroVertical").textContent(), "—");
  assert.equal(await page.locator("#accelVertical").textContent(), "—");
  assert.match(
    await page.locator("#imuReadingWarning").textContent(),
    /unavailable/,
  );
  await page.evaluate(() =>
    window.mockSocket.deliver({
      type: "imu_reading",
      valid: true,
      gyroRadS: [1, 2, 3],
      accelMps2: [4, 5, 6],
      saturated: true,
    }),
  );
  // Missing vertical calibration leaves projections unavailable, while XYZ stays live.
  assert.equal(await page.locator("#gyroVertical").textContent(), "—");
  assert.equal(await page.locator("#accelVertical").textContent(), "—");
  assert.match(
    await page.locator("#imuReadingWarning").textContent(),
    /saturation/,
  );
  await page.waitForFunction(() =>
    document.getElementById("imuReadingWarning").textContent.includes("stale"),
  );
  assert.equal(await page.locator("#accelX").textContent(), "—");
  assert.equal(
    await page.evaluate(() =>
      window.mockCommands.some((c) => c.type === "get_status"),
    ),
    true,
  );
  await page.evaluate(() =>
    window.mockSocket.deliver({
      type: "imu_reading",
      valid: true,
      gyroRadS: [0, 0, 0],
      accelMps2: [0, 0, 9.80665],
      sampleAgeMs: 20,
    }),
  );
  assert.equal(await page.locator("#imuReadingWarning").isHidden(), true);

  // Instructions are native, collapsed disclosure widgets; live controls stay visible.
  const instructions = page.locator("#calibrationInstructions");
  assert.equal(await instructions.evaluate((el) => el.open), false);
  assert.equal(await instructions.locator("p").first().isVisible(), false);
  await instructions.locator("summary").click();
  assert.equal(await instructions.locator("p").first().isVisible(), true);
  await instructions.locator("summary").click();
  assert.equal(
    await page.locator("#measurementInstructions").evaluate((el) => el.open),
    false,
  );
  assert.equal(
    await page.locator("#deviceInstructions").evaluate((el) => el.open),
    false,
  );
  const deliver = async (message) =>
    page.evaluate((d) => window.mockSocket.deliver(d), message);
  const progress = async (kind, face, fraction, waitingForFace = false) => {
    await deliver({
      type: "calibration_progress",
      kind,
      face,
      fraction,
      waitingForFace,
      overallFraction: kind === "six_face" ? (face + fraction) / 6 : fraction,
      collectedSamples: Math.round(
        fraction * (kind === "vertical" ? 520 : 312),
      ),
      targetSamples: kind === "vertical" ? 520 : 312,
      remainingS: (kind === "vertical" ? 5 : 3) * (1 - fraction),
    });
  };
  const result = async (success, message, cancelled = false) => {
    await deliver({ type: "calibration_result", success, message, cancelled });
    assert.doesNotMatch(
      await page.locator("#calibrationProgress").textContent(),
      /another connection/,
    );
    await page.evaluate(() =>
      window.mockSocket.deliver(window.mockStatus("idle")),
    );
  };
  // Cancel before any device acknowledgement; late progress must not undo "Cancelling".
  await page.locator('[data-cal="quick"]').click();
  assert.match(
    await page.locator("#calibrationProgress").textContent(),
    /Starting/,
  );
  assert.equal(await page.locator("#cancelCalibration").isEnabled(), true);
  await page.locator("#cancelCalibration").click();
  assert.match(
    await page.locator("#calibrationProgress").textContent(),
    /Cancelling/,
  );
  await progress("quick", 0, 0);
  assert.match(
    await page.locator("#calibrationProgress").textContent(),
    /Cancelling/,
  );
  assert.equal(await page.locator("#cancelCalibration").isDisabled(), true);
  assert.deepEqual(
    await page.evaluate(() =>
      window.mockCommands
        .filter((d) =>
          ["start_calibration", "cancel_calibration"].includes(d.type),
        )
        .map((d) => d.type),
    ),
    ["start_calibration", "cancel_calibration"],
  );
  await result(
    false,
    "Calibration cancelled. Previous calibration kept.",
    true,
  );
  assert.match(
    await page.locator("#calibrationProgress").textContent(),
    /cancelled.*kept/,
  );
  // Six-face waiting can be cancelled, or advanced with the clearly labelled capture button.
  await page.locator('[data-cal="six_face"]').click();
  await progress("six_face", 0, 0, true);
  assert.match(
    await page.locator("#calibrationProgress").textContent(),
    /Face 1\/6.*waiting/,
  );
  assert.equal(
    await page.locator("#captureFace").textContent(),
    "Capture +X face",
  );
  assert.equal(await page.locator("#cancelCalibration").isEnabled(), true);
  await page.locator("#cancelCalibration").click();
  await result(false, "Cancelled", true);
  await page.locator('[data-cal="six_face"]').click();
  await progress("six_face", 0, 0, true);
  await page.locator("#captureFace").click();
  assert.equal(await page.locator("#captureFace").isVisible(), false);
  await progress("six_face", 0, 0.5);
  assert.match(
    await page.locator("#calibrationProgress").textContent(),
    /50% captured/,
  );
  assert.match(
    await page.locator("#calibrationDetail").textContent(),
    /1.5 s remaining.*156\/312/,
  );
  assert.ok(
    Math.abs(
      (await page.locator("#calProgress").evaluate((el) => el.value)) - 1 / 12,
    ) < 1e-8,
  );
  await deliver({
    type: "error",
    code: "calibration_motion",
    message: "Movement detected",
  });
  await progress("six_face", 0, 0, true);
  assert.match(
    await page.locator("#calibrationDetail").textContent(),
    /Movement detected/,
  );
  assert.equal(await page.locator("#calibrationError").isVisible(), true);
  assert.match(
    await page.locator("#calibrationError").textContent(),
    /Movement detected/,
  );
  assert.equal(
    await page.locator("#calibrationFeedback").getAttribute("data-state"),
    "warning",
  );
  await page.locator("#captureFace").click();
  await progress("six_face", 1, 0.5);
  assert.equal(await page.locator("#calibrationError").isHidden(), true);
  assert.match(
    await page.locator("#calibrationProgress").textContent(),
    /Face 2\/6/,
  );
  assert.doesNotMatch(
    await page.locator("#calibrationDetail").textContent(),
    /Movement detected/,
  );
  await page.locator("#cancelCalibration").click();
  await result(false, "Cancelled", true);
  // Calibration failures appear in full beside the buttons, and clear on retry.
  await page.locator('[data-cal="quick"]').click();
  await progress("quick", 0, 0.75);
  await result(
    false,
    "Gyro variance too high: keep the sensor still and retry",
  );
  assert.equal(await page.locator("#calibrationError").isVisible(), true);
  assert.equal(
    await page.locator("#calibrationError").textContent(),
    "Gyro variance too high: keep the sensor still and retry",
  );
  assert.equal(
    await page.locator("#calibration > #calibrationError").count(),
    1,
  );
  // Sampling feedback, positive completion, failure, and rejected starts all remain inline.
  await page.locator('[data-cal="quick"]').click();
  assert.equal(await page.locator("#calibrationError").isHidden(), true);
  await progress("quick", 0, 0.25);
  assert.match(await page.locator("#calibrationProgress").textContent(), /25%/);
  assert.equal(await page.locator("#start").isDisabled(), true);
  await page.evaluate(() =>
    window.mockSocket.deliver(window.mockStatus("calibrating")),
  );
  await result(true, "Calibration saved");
  assert.equal(
    await page.locator("#calibrationFeedback").getAttribute("data-state"),
    "success",
  );
  assert.equal(
    await page.locator("#calProgress").evaluate((el) => el.value),
    1,
  );
  await page
    .getByRole("button", { name: "Calibrate vertical axis", exact: true })
    .click();
  await progress("vertical", 0, 0.5);
  assert.match(
    await page.locator("#calibrationDetail").textContent(),
    /Averaging residual pendulum motion.*2.5 s remaining/,
  );
  assert.equal(await page.locator("#cancelCalibration").isEnabled(), true);
  await result(
    false,
    "Movement or unstable gravity: retry on a stable support",
  );
  assert.equal(
    await page.locator("#calibrationFeedback").getAttribute("data-state"),
    "error",
  );
  assert.equal(await page.locator("#cancelCalibration").isDisabled(), true);
  await page.locator('[data-cal="quick"]').click();
  await deliver({
    type: "error",
    code: "imu_missing",
    message: "LSM6DSL not detected",
  });
  assert.match(
    await page.locator("#calibrationProgress").textContent(),
    /not detected/,
  );
  assert.equal(await page.locator('[data-cal="quick"]').isEnabled(), true);
  await page.evaluate(() =>
    window.mockSocket.deliver(window.mockStatus("calibrating")),
  );
  assert.match(
    await page.locator("#calibrationProgress").textContent(),
    /another connection/,
  );
  assert.equal(await page.locator("#cancelCalibration").isDisabled(), true);
  await page.evaluate(() =>
    window.mockSocket.deliver(window.mockStatus("idle")),
  );
  await page.locator('[data-cal="quick"]').click();
  await page.evaluate(() => window.mockSocket.close());
  assert.match(
    await page.locator("#calibrationProgress").textContent(),
    /connection lost/,
  );
  assert.equal(await page.locator("#cancelCalibration").isDisabled(), true);
  await page.waitForFunction(() => !document.getElementById("start").disabled);
  await page.locator("#start").click();
  await page.waitForFunction(() =>
    document.getElementById("captureState").textContent.includes("1248"),
  );
  await page.locator("#stop").click();
  await page.waitForFunction(() => !document.getElementById("solve").disabled);
  await page.locator("#saveParameters").click();
  assert.equal(
    await page.evaluate(() =>
      localStorage.getItem("inertia-meter-parameters-v1"),
    ),
    null,
  );
  await page.locator("#massKg").fill("2");
  await page.locator("#separationCm").fill("30");
  await page.locator("#lengthCm").fill("80");
  assert.match(await page.locator("#parameterStatus").textContent(), /Unsaved/);
  await page.locator("#saveParameters").click();
  assert.match(
    await page.locator("#parameterStatus").textContent(),
    /saved in this browser/,
  );
  const savedParameters = await page.evaluate(() =>
    JSON.parse(localStorage.getItem("inertia-meter-parameters-v1")),
  );
  assert.deepEqual(Object.keys(savedParameters).sort(), [
    "geometry",
    "solverId",
  ]);
  assert.equal(savedParameters.geometry.separationM, 0.3);
  assert.equal(savedParameters.geometry.lengthM, 0.8);

  // Hover paints a vertical cursor; the selection highlight appears before release.
  await page.locator("#plot").scrollIntoViewIfNeeded();
  const plotBox = await page.locator("#plot").boundingBox();
  await page.mouse.move(plotBox.x + 120, plotBox.y + 80);
  await page.evaluate(() => new Promise(requestAnimationFrame));
  assert.ok(
    await page.locator("#plot").evaluate((canvas) => {
      const d = canvas.getContext("2d").getImageData(118, 30, 5, 100).data;
      let pixels = 0;
      for (let i = 0; i < d.length; i += 4)
        if (
          Math.abs(d[i] - 82) <= 3 &&
          Math.abs(d[i + 1] - 107) <= 3 &&
          Math.abs(d[i + 2] - 95) <= 3 &&
          d[i + 3] > 70
        )
          pixels++;
      return pixels > 10;
    }),
  );
  await page.mouse.down();
  await page.mouse.move(plotBox.x + 300, plotBox.y + 80, { steps: 6 });
  await page.evaluate(() => new Promise(requestAnimationFrame));
  assert.ok(
    await page.locator("#plot").evaluate((canvas) => {
      const p = canvas.getContext("2d").getImageData(180, 70, 1, 1).data;
      return (
        p[0] > 200 &&
        p[1] > 130 &&
        p[1] < 190 &&
        p[2] < 100 &&
        p[3] > 20 &&
        p[3] < 60
      );
    }),
  );
  assert.equal(await page.locator("#selectionStart").inputValue(), "0.0");
  await page.mouse.up();
  assert.notEqual(await page.locator("#selectionStart").inputValue(), "0.0");
  await page.locator("#all").click();
  assert.equal(await page.locator("#selectionStart").inputValue(), "0.0");
  assert.equal(await page.locator("#selectionEnd").inputValue(), "12.0");
  assert.equal(await page.locator("#applySelection").isHidden(), true);
  // Periodic status must preserve intermediate text even when its numeric
  // value still equals the committed start, then let the user erase it.
  await page.locator("#selectionStart").fill("0");
  await page.evaluate(() =>
    window.mockSocket.deliver(window.mockStatus("idle")),
  );
  assert.equal(await page.locator("#selectionStart").inputValue(), "0");
  assert.equal(await page.locator("#applySelection").isHidden(), true);
  await page.locator("#selectionStart").press("Backspace");
  await page.evaluate(() =>
    window.mockSocket.deliver(window.mockStatus("idle")),
  );
  assert.equal(await page.locator("#selectionStart").inputValue(), "");
  assert.equal(await page.locator("#applySelection").isVisible(), true);
  await page.locator("#selectionStart").press("Enter");
  assert.equal(await page.locator("#selectionStart").inputValue(), "");
  await page.locator("#selectionStart").fill(".5");
  assert.equal(await page.locator("#applySelection").isVisible(), true);
  await page.locator("#selectionStart").fill("0");
  assert.equal(await page.locator("#applySelection").isHidden(), true);
  await page.locator("#selectionStart").fill(".5");
  await page.locator("#selectionEnd").fill("");
  await page.evaluate(() =>
    window.mockSocket.deliver(window.mockStatus("idle")),
  );
  assert.equal(await page.locator("#selectionEnd").inputValue(), "");
  await page.locator("#selectionEnd").fill("10");
  await page.locator("#selectionEnd").press("Enter");
  assert.equal(await page.locator("#applySelection").isHidden(), true);
  assert.equal(await page.locator("#selectionStart").inputValue(), "0.5");
  assert.equal(await page.locator("#selectionEnd").inputValue(), "10.0");
  assert.equal(await page.locator("#rangeLabel").textContent(), "0.5–10.0 s");
  await page.locator("#selectionEnd").fill(".1");
  await page.locator("#selectionEnd").press("Enter");
  assert.equal(await page.locator("#applySelection").isVisible(), true);
  assert.equal(await page.locator("#rangeLabel").textContent(), "0.5–10.0 s");
  assert.match(
    await page.locator("#notice").textContent(),
    /increasing interval/,
  );
  await page.locator("#selectionEnd").fill("9.5");
  await page.locator("#applySelection").click();
  assert.equal(await page.locator("#applySelection").isHidden(), true);
  assert.equal(await page.locator("#rangeLabel").textContent(), "0.5–9.5 s");
  await page.locator("#selectionEnd").fill("10");
  await page.locator("#selectionStart").press("Enter");
  assert.equal(await page.locator("#applySelection").isHidden(), true);
  assert.equal(await page.locator("#rangeLabel").textContent(), "0.5–10.0 s");
  // The device is now unavailable. No future asset request may succeed.
  await context.setOffline(true);
  await page.evaluate(() => window.mockSocket.close());
  assert.equal(await page.locator("#imuReadingWarning").isHidden(), true);
  assert.equal(await page.locator("#battery").textContent(), "Battery —");
  assert.equal(await page.locator("#gyroZ").textContent(), "—");
  await page.locator("#solve").click();
  await page.waitForFunction(() =>
    document.getElementById("result").textContent.includes("Iᶻ ="),
  );
  assert.match(await page.locator("#result").textContent(), /0\.0218/);
  assert.match(await page.locator("#connection").textContent(), /Disconnected/);
  const downloadPromise = page.waitForEvent("download");
  await page.locator("#exportJSON").click();
  const download = await downloadPromise;
  const exported = JSON.parse(await readFile(await download.path(), "utf8"));
  assert.equal(exported.samples.length, 1248);
  assert.deepEqual(exported.selection, [0.5, 10]);
  assert.equal(exported.fit.solverId, "damped-sinusoid-nlls");
  assert.equal(exported.geometry.separationM, 0.3);
  assert.equal(exported.geometry.lengthM, 0.8);
  assert.equal(exported.geometry.sigmaSeparationM, 0.005);
  assert.equal(exported.geometry.sigmaLengthM, 0.01);
  await page.locator("#all").click();
  await page.locator("#solve").click();
  await page.waitForFunction(() =>
    document.getElementById("result").textContent.includes("Iᶻ ="),
  );
  await page.locator("#separationCm").fill("99");
  await page.locator("#lengthCm").fill("123");
  await page.locator("#import").setInputFiles({
    name: "recording.json",
    mimeType: "application/json",
    buffer: Buffer.from(JSON.stringify(exported)),
  });
  await page.waitForFunction(() =>
    document.getElementById("notice").textContent.includes("Imported"),
  );
  assert.equal(await page.locator("#selectionStart").inputValue(), "0.5");
  assert.equal(await page.locator("#selectionEnd").inputValue(), "10.0");
  assert.equal(await page.locator("#applySelection").isHidden(), true);
  await page.locator("#solve").click();
  await page.waitForFunction(() =>
    document.getElementById("result").textContent.includes("Iᶻ ="),
  );
  assert.equal(await page.locator("#separationCm").inputValue(), "30");
  assert.equal(await page.locator("#lengthCm").inputValue(), "80");
  assert.equal(await page.locator("#parameters #solveForm").count(), 1);
  assert.equal(await page.locator("#measure #solve").count(), 1);
  assert.deepEqual(
    await page
      .locator("main > section")
      .evaluateAll((sections) => sections.slice(0, 3).map((s) => s.id)),
    ["calibration", "parameters", "measure"],
  );
  const measureBox = await page.locator("#parameters").boundingBox();
  const calibrationBox = await page.locator("#calibration").boundingBox();
  assert.ok(Math.abs(measureBox.y - calibrationBox.y) < 1);
  assert.ok(measureBox.x > calibrationBox.x + calibrationBox.width);
  assert.equal(await page.locator("main > section:visible").count(), 6);
  await page.screenshot({ path: "/tmp/inertia-desktop.png", fullPage: true });
  await page.setViewportSize({ width: 390, height: 844 });
  assert.equal(
    await page.evaluate(
      () => document.documentElement.scrollWidth <= innerWidth,
    ),
    true,
  );
  await page.waitForFunction(() =>
    document.querySelector('nav[role="tablist"]'),
  );
  assert.equal(await page.locator("main > section:visible").count(), 1);
  // Invalid Save focused Parameters on desktop; preserve that tab at the breakpoint.
  assert.equal(await page.locator("#parameters").isVisible(), true);
  for (const [label, panel] of [
    ["Parameters", "parameters"],
    ["Measure", "measure"],
    ["Results", "results"],
    ["Calibration", "calibration"],
    ["WiFi / device", "device"],
    ["How it works", "how"],
  ]) {
    await page.getByRole("tab", { name: label, exact: true }).click();
    assert.equal(await page.locator(`#${panel}`).isVisible(), true);
    assert.equal(await page.locator("main > section:visible").count(), 1);
    assert.equal(
      await page.locator("#statusBar #connection").isVisible(),
      true,
    );
    assert.equal(await page.locator("#statusBar #battery").isVisible(), true);
    assert.equal(
      await page.locator("#statusBar #calibrationValidity").isVisible(),
      true,
    );
    assert.equal(
      await page.locator("#statusBar #calibrationProgress").isVisible(),
      true,
    );

    assert.equal(
      await page
        .getByRole("tab", { name: label, exact: true })
        .getAttribute("aria-selected"),
      "true",
    );
  }
  // Fit lives in Measure and validates the form on the separate Parameters tab.
  await page.getByRole("tab", { name: "Parameters", exact: true }).click();
  await page.locator("#lengthCm").fill("");
  await page.getByRole("tab", { name: "Measure", exact: true }).click();
  await page.locator("#solve").click();
  assert.equal(await page.locator("#measure").isVisible(), true);
  assert.equal(await page.locator("#fitError").isVisible(), true);
  assert.match(await page.locator("#fitError").textContent(), /Wire length L/);
  await page.getByRole("tab", { name: "Parameters", exact: true }).click();
  await page.locator("#lengthCm").fill("80");
  await page.getByRole("tab", { name: "Measure", exact: true }).click();
  await page.locator("#solve").click();
  await page.waitForFunction(() =>
    document.getElementById("result").textContent.includes("Iᶻ ="),
  );
  await page.getByRole("tab", { name: "Results", exact: true }).click();
  assert.equal(await page.locator("#massKg").inputValue(), "2");
  assert.match(await page.locator("#result").textContent(), /0\.0218/);
  await page.getByRole("tab", { name: "Results", exact: true }).focus();
  await page.keyboard.press("ArrowRight");
  assert.equal(await page.locator("#device").isVisible(), true);
  await page.keyboard.press("End");
  assert.equal(await page.locator("#how").isVisible(), true);
  await page.evaluate(() => window.scrollTo(0, document.body.scrollHeight));
  await page.keyboard.press("Home");
  assert.equal(await page.evaluate(() => window.scrollY), 0);
  assert.equal(await page.locator("#calibration").isVisible(), true);
  await page.getByRole("tab", { name: "Measure", exact: true }).click();
  await page.waitForFunction(() => document.getElementById("plot").width > 0);
  assert.match(await page.locator("#captureState").textContent(), /1248/);
  // A breakpoint change reveals the same panels, preserving tab and form state.
  await page.setViewportSize({ width: 960, height: 900 });
  await page.waitForFunction(
    () => !document.querySelector('nav[role="tablist"]'),
  );
  assert.equal(await page.locator("main > section:visible").count(), 6);
  assert.equal(await page.locator("#massKg").inputValue(), "2");
  await page.setViewportSize({ width: 959, height: 900 });
  await page.waitForFunction(() =>
    document.querySelector('nav[role="tablist"]'),
  );
  assert.equal(await page.locator("main > section:visible").count(), 1);
  await page.evaluate(() => {
    location.hash = "#device";
  });
  await page.waitForFunction(() => !document.getElementById("device").hidden);
  await page.getByRole("tab", { name: "Measure", exact: true }).click();
  await page.setViewportSize({ width: 390, height: 844 });
  await page.getByRole("tab", { name: "Calibration", exact: true }).click();
  await page.screenshot({ path: "/tmp/inertia-mobile.png", fullPage: true });
  await page.getByRole("tab", { name: "How it works", exact: true }).click();
  await page.evaluate(() => window.scrollTo(0, document.body.scrollHeight));
  const statusBox = await page.locator("#statusBar").boundingBox();
  assert.ok(statusBox.y >= 0 && statusBox.y + statusBox.height <= 844);
  assert.equal(await page.locator("#imuReadingStatus").count(), 0);
  assert.doesNotMatch(
    await page.locator("#calibration").textContent(),
    /Vertical: gyro rotation/,
  );
  await context.setOffline(false);
  await page.clock.install();
  await page.reload();
  await page.waitForFunction(() =>
    document.getElementById("parameterStatus").textContent.includes("restored"),
  );
  await page.getByRole("tab", { name: "Parameters", exact: true }).click();
  assert.equal(await page.locator("#massKg").inputValue(), "2");
  assert.equal(await page.locator("#separationCm").inputValue(), "30");
  assert.equal(await page.locator("#lengthCm").inputValue(), "80");
  assert.equal(await page.locator("#sigmaSeparationCm").inputValue(), "0.5");
  assert.equal(await page.locator("#sigmaLengthCm").inputValue(), "1");
  assert.equal(
    await page.locator("#solver").inputValue(),
    savedParameters.solverId,
  );
  assert.match(await page.locator("#captureState").textContent(), /0 samples/);

  // With all device messages stalled, only an idle connection is restarted.
  await page.evaluate(() => {
    window.stalledSocket = window.mockSocket;
  });
  await page.clock.fastForward(9000);
  assert.equal(await page.evaluate(() => window.stalledSocket.readyState), 3);
  assert.match(
    await page.locator("#notice").textContent(),
    /communication stalled/,
  );
  await page.clock.runFor(3010);
  assert.equal(
    await page.evaluate(
      () =>
        window.mockSocket !== window.stalledSocket &&
        window.mockSocket.readyState === 1,
    ),
    true,
  );
  assert.equal(await page.locator("#imuReadingWarning").isHidden(), true);
  await page.evaluate(() =>
    window.mockSocket.deliver(window.mockStatus("calibrating")),
  );
  await page.clock.fastForward(9000);
  assert.equal(await page.evaluate(() => window.mockSocket.readyState), 1);

  assert.deepEqual(errors, []);
  console.log(
    "PASS: live batches, selection, offline solve/re-solve/import/export, worker, calibration cancellation/progress/disclosures, live axes/freshness, mobile tabs/desktop tiles",
  );
} finally {
  await browser.close();
  await new Promise((r) => server.close(r));
}
