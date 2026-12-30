#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")"
qt=${QT_ROOT:-/home/gl/Qt/6.7.3/gcc_64}
sdk=${RCI_ROOT-/media/gl/KTData/hardware/RayCommInterface/install/RayCommInterface-2.4.10}
if [[ ! -f "$sdk/include/RayCommInterface/RayCommInterface.h" ]]; then sdk=""; fi
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$qt" -DRCI_ROOT="$sdk"
cmake --build build -j4
