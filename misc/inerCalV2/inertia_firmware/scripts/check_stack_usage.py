"""Guard nested firmware paths against large stack-local buffers (RISC-V build)."""
from pathlib import Path

# Individual frame limits, not a claim about total task high-water usage.
# The 8 KiB loop task also needs room for WebSocket, TCP/IP and JSON calls;
# the 4 KiB sensor task runs poll() -> process() -> Calibration::finishWindow().
FRAME_LIMITS = {
    "main.cpp.su": {
        "void onMessage(": 1024,
        "void status(": 1024,
        "void calibrationResult(": 1024,
        "void sensorLoop(": 2048,
        "void handleSensorEvents(": 1024,
        "bool sendSampleBatch(": 2048,
        "void serviceAcquisition(": 256,
        "void beginStop(": 1024,
        "void finishAcquisition(": 1024,
    },
    "sensor_service.cpp.su": {
        "bool SensorService::poll(": 768,
        "bool SensorService::process(": 512,
        "void SensorService::handleRequest(": 512,
        "const char* Calibration::finishWindow(": 512,
    },
}


def check(build_src):
    failures = []
    for name, limits in FRAME_LIMITS.items():
        failures += check_report(build_src / name, limits)
    if failures:
        raise RuntimeError("; ".join(failures))


def check_report(report, limits):
    if not report.exists():
        raise RuntimeError(f"Missing {report}; compile with -fstack-usage")
    entries = [line.split("\t") for line in report.read_text().splitlines()]
    failures = []
    for signature, limit in limits.items():
        matches = [entry for entry in entries if len(entry) >= 3 and signature in entry[0]]
        if not matches:
            failures.append(f"No stack usage entry for {signature}")
            continue
        size = max(int(entry[1]) for entry in matches)
        print(f"Stack frame: {signature[:-1]} {size} bytes (limit {limit})")
        if size > limit or any(entry[2] != "static" for entry in matches):
            failures.append(f"{signature[:-1]} exceeds its bounded stack budget")
    return failures


try:
    Import("env")
except NameError:
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-src", type=Path, default=Path(".pio/build/seeed_xiao_esp32c3/src"))
    args = parser.parse_args()
    try:
        check(args.build_src)
    except RuntimeError as exc:
        parser.exit(1, f"Stack check failed: {exc}\n")
else:
    def after_link(source, target, env):
        check(Path(env.subst("$BUILD_DIR")) / "src")

    env.AddPostAction("$BUILD_DIR/${PROGNAME}.elf", after_link)
