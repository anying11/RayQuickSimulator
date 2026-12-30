#!/usr/bin/env bash
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$(mktemp -d)"
echo "Test output $PWD"
mkdir data
cp "$root/data/calibration.yaml" data/
"$root/build/RayDeviceSimulator" --headless --data "$PWD/data" --count 8 > server.log 2>&1 &
server=$!
trap 'kill "$server" 2>/dev/null || true' EXIT
sleep 0.5
kill -0 "$server" || { cat server.log; exit 1; }
timeout 50 "$root/build/sdk_test" || { tail -16 server.log; exit 1; }
env LD_LIBRARY_PATH="${RAYVISION_ROOT:-/media/gl/KTData/algo/install/RayVision-Dev-2.0.2-rc1-linux-x86_64}/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    "$root/build/camera_test" --calibration data/calibration.yaml received.yaml
python3 "$root/tests/protocol.py"
