#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")"
if [[ ! -x ./build/RayDeviceSimulator ]]; then ./build.sh; fi
exec ./build/RayDeviceSimulator --data "$PWD/data" "$@"
