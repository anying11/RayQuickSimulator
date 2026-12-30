#!/usr/bin/env bash
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
models=${CAD_MODELS:-/media/gl/KTData/CadModel/1}
rv=${RAYVISION_ROOT:-/media/gl/KTData/algo/install/RayVision-Dev-2.0.2-rc1-linux-x86_64}
export LD_LIBRARY_PATH="$rv/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
cd "$(mktemp -d)"
echo "Test output $PWD"
mkdir -p data/{7,8}
cp "$root/data/calibration.yaml" data/
cp "$models/白色校验板/点坐标.txt" data/7/targets.txt
cp "$models/中创2号楼墙面/墙面单点.txt" data/8/targets.txt
"$root/build/camera_test" --serve "$PWD/data" >server.log 2>&1 &
pid=$!
trap 'kill "$pid" 2>/dev/null || true' EXIT
sleep 0.6
kill -0 "$pid" || { cat server.log;exit 1; }
for n in 7 8; do
    timeout 30 "$root/build/camera_test" "data/$n/targets.txt" data/calibration.yaml "127.0.0.$n" || { tail -20 server.log;exit 1; }
done

timeout 55 "$root/build/target_test" 7 || { tail -20 server.log;exit 1; }
