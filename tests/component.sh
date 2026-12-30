#!/usr/bin/env bash
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root/build"
python3 ../tests/link_probe.py "${RAYQUICK_BUILD:-/home/gl/softWare/RayQuick_RefactoredVersion/build/kylin/Release}"
cd "$(mktemp -d)"
echo "Test output $PWD"
mkdir -p data/1
if [[ -n "${BOARD_TXT:-}" ]]; then cp "$BOARD_TXT" data/1/targets.txt; fi
cp "$root/data/calibration.yaml" data/
"$root/build/RayDeviceSimulator" --headless --data "$PWD/data" >server.log 2>&1 &
server=$!
trap 'kill "$server" 2>/dev/null || true' EXIT
sleep 0.5
kill -0 "$server" || { cat server.log; exit 1; }
timeout 30 "$root/build/probe"
grep -q 'AddToData  坐标点 3' server.log
grep -q 'PolygonLaserOn' server.log
grep -q 'PauseLaser' server.log
