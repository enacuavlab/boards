#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
test_dir=$(mktemp -d /tmp/inertia-native.XXXXXX)
trap 'rm -rf "$test_dir"' EXIT
for source in tests/calibration.cpp tests/vertical_calibration.cpp tests/power.cpp tests/sample_timing.cpp tests/sample_batch.cpp tests/sample_ring.cpp tests/rate_estimator.cpp tests/captive_dns.cpp; do
  binary="$test_dir/$(basename "$source" .cpp)"
  "${CXX:-g++}" -std=c++17 -Wall -Wextra -Werror -Iinclude "$source" -o "$binary"
  "$binary"
done
