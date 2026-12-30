#!/usr/bin/env bash
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
models=${CAD_MODELS:-/media/gl/KTData/CadModel/1}
cd "$(mktemp -d)"
echo "Test output $PWD"
mkdir -p data/{1,2}
cp "$root/data/calibration.yaml" data/
cp "$models/白色校验板/点坐标.txt" data/1/targets.txt
cp "$models/中创2号楼墙面/墙面单点.txt" data/2/targets.txt
"$root/build/RayDeviceSimulator" --headless --count 2 --data "$PWD/data" >server.log 2>&1 &
pid=$!
trap 'kill "$pid" 2>/dev/null || true' EXIT
sleep 0.6
kill -0 "$pid" || { cat server.log;exit 1; }
timeout 55 "$root/build/target_test" || { tail -12 server.log;exit 1; }
