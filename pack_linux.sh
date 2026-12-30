
#!/usr/bin/env bash
set -Eeuo pipefail

# ============================================================
# RayDeviceSimulator Linux Release Packaging
#
# Qt: Qt Official Installer / GCC 64-bit
# CMake: Release
# Dependencies: Qt6 / Eigen / OpenCV / RayVision
#
# Usage:
#   ./package_linux.sh
#
# Optional environment variables:
#   QT_DIR
#   BUILD_DIR
#   OUTPUT_DIR
#   RAYVISION_ROOT
#   EIGEN_INCLUDE
#   OPENCV_INCLUDE
#   OPENCV_CORE
#   OPENCV_CALIB3D
#   RCI_ROOT
#   PATCHELF
# ============================================================

ROOT="${PROJECT_ROOT:-$(cd -- "$(dirname -- "$0")" && pwd)}"

BUILD="${BUILD_DIR:-$ROOT/build/linux-release}"
OUTPUT="${OUTPUT_DIR:-$ROOT/dist}"

NAME="RayDeviceSimulator"
PACKAGE_NAME="RayDeviceSimulator-linux-x86_64"

# ------------------------------------------------------------
# SDK paths
# ------------------------------------------------------------

RAYVISION_ROOT="${RAYVISION_ROOT:-/media/gl/KTData/algo/install/RayVision-Dev-2.0.2-rc1-linux-x86_64}"

# Eigen and OpenCV can also be specified through environment variables.
EIGEN_INCLUDE="${EIGEN_INCLUDE:-}"
OPENCV_INCLUDE="${OPENCV_INCLUDE:-}"
OPENCV_CORE="${OPENCV_CORE:-}"
OPENCV_CALIB3D="${OPENCV_CALIB3D:-}"

RCI_ROOT="${RCI_ROOT:-}"

fail() {
    echo "[ERROR] $*" >&2
    exit 1
}

info() {
    echo
    echo "============================================================"
    echo "$*"
    echo "============================================================"
}

# ------------------------------------------------------------
# 1. Find Qt official installation
# ------------------------------------------------------------

info "[1/8] Checking Qt environment"

QT=""

if [[ -n "${QT_DIR:-}" ]]; then
    QT="$QT_DIR"
else
    for candidate in \
        /opt/Qt/*/gcc_64 \
        "$HOME"/Qt/*/gcc_64
    do
        if [[ -f "$candidate/lib/cmake/Qt6/Qt6Config.cmake" ]]; then
            QT="$candidate"
        fi
    done
fi

[[ -n "$QT" ]] || fail "Cannot find Qt official GCC 64-bit installation."

QT="$(realpath "$QT")"

QT_CONFIG="$QT/lib/cmake/Qt6/Qt6Config.cmake"
QT_PLUGINS="$QT/plugins"
QT_LIB="$QT/lib"

[[ -f "$QT_CONFIG" ]] || fail "Qt6Config.cmake not found."
[[ -d "$QT_PLUGINS/platforms" ]] || fail "Qt platforms plugins not found."
[[ -f "$QT_PLUGINS/platforms/libqxcb.so" ]] || fail "Qt XCB plugin not found."

echo "Qt directory: $QT"

# ------------------------------------------------------------
# 2. Check SDK
# ------------------------------------------------------------

info "[2/8] Checking SDK dependencies"

[[ -d "$RAYVISION_ROOT/include" ]] || fail "RayVision include directory not found."
[[ -d "$RAYVISION_ROOT/lib" ]] || fail "RayVision lib directory not found."

# Eigen: use supplied path or locate it automatically.
if [[ -z "$EIGEN_INCLUDE" ]]; then
    for candidate in \
        /media/gl/KTData/vcpkg_installed/x64-linux/include/eigen3 \
        /usr/include/eigen3 \
        /usr/local/include/eigen3
    do
        if [[ -f "$candidate/Eigen/Core" ]]; then
            EIGEN_INCLUDE="$candidate"
            break
        fi
    done
fi

[[ -f "$EIGEN_INCLUDE/Eigen/Core" ]] || fail "Eigen/Core not found."

# OpenCV can be discovered by CMake if these values are empty.
echo "RayVision: $RAYVISION_ROOT"
echo "Eigen:     $EIGEN_INCLUDE"

# Optional RCI SDK.
if [[ -n "$RCI_ROOT" ]]; then
    [[ -d "$RCI_ROOT/include" ]] || fail "RCI include directory not found."
    [[ -d "$RCI_ROOT/lib" ]] || fail "RCI lib directory not found."
fi

# ------------------------------------------------------------
# 3. Check build tools
# ------------------------------------------------------------

info "[3/8] Checking build tools"

for tool in cmake c++ python3 readelf ldd patchelf tar; do
    command -v "$tool" >/dev/null 2>&1 || fail "Missing tool: $tool"
done

PATCH="${PATCHELF:-$(command -v patchelf)}"

# ------------------------------------------------------------
# 4. Configure CMake
# ------------------------------------------------------------

info "[4/8] Configuring Release build"

mkdir -p "$BUILD" "$OUTPUT"

CMAKE_ARGS=(
    -S "$ROOT"
    -B "$BUILD"
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_PREFIX_PATH="$QT"
    -DQt6_DIR="$QT/lib/cmake/Qt6"
    -DRAYVISION_ROOT="$RAYVISION_ROOT"
    -DEIGEN_INCLUDE="$EIGEN_INCLUDE"
)

# Optional OpenCV paths.
[[ -z "$OPENCV_INCLUDE" ]] || CMAKE_ARGS+=("-DOPENCV_INCLUDE=$OPENCV_INCLUDE")
[[ -z "$OPENCV_CORE" ]] || CMAKE_ARGS+=("-DOPENCV_CORE=$OPENCV_CORE")
[[ -z "$OPENCV_CALIB3D" ]] || CMAKE_ARGS+=("-DOPENCV_CALIB3D=$OPENCV_CALIB3D")

if [[ -n "$RCI_ROOT" ]]; then
    CMAKE_ARGS+=("-DRCI_ROOT=$RCI_ROOT")
fi

cmake "${CMAKE_ARGS[@]}"

# ------------------------------------------------------------
# 5. Build
# ------------------------------------------------------------

info "[5/8] Building RayDeviceSimulator"

cmake --build "$BUILD" \
    --target RayDeviceSimulator \
    --parallel "$(nproc)"

APP="$BUILD/$NAME"

[[ -x "$APP" ]] || fail "Executable not found: $APP"

# ------------------------------------------------------------
# 6. Prepare package
# ------------------------------------------------------------

info "[6/8] Preparing deployment directory"

for dst in "$OUTPUT/$PACKAGE_NAME" "$OUTPUT/$PACKAGE_NAME.tar.gz"; do
    [[ ! -e "$dst" && ! -L "$dst" ]] ||
        fail "Destination already exists: $dst"
done

WORK="$(mktemp -d "$OUTPUT/.deploy.XXXXXXXX")"
trap 'rm -rf -- "$WORK"' EXIT

PKG="$WORK/$PACKAGE_NAME"

mkdir -p "$PKG/lib"
mkdir -p "$PKG/plugins/platforms"

install -m755 "$APP" "$PKG/$NAME"

# Copy the Qt XCB platform plugin.
cp -L "$QT_PLUGINS/platforms/libqxcb.so" \
    "$PKG/plugins/platforms/"

# Optional Qt plugin categories.
for plugin in \
    imageformats \
    tls \
    iconengines \
    styles \
    platforminputcontexts \
    networkinformation
do
    if [[ -d "$QT_PLUGINS/$plugin" ]]; then
        mkdir -p "$PKG/plugins/$plugin"
        cp -aL "$QT_PLUGINS/$plugin/." "$PKG/plugins/$plugin/"
    fi
done

# qt.conf
cat > "$PKG/qt.conf" <<'EOF'
[Paths]
Prefix=.
Libraries=lib
Plugins=plugins
EOF

# ------------------------------------------------------------
# 7. Runtime scripts
# ------------------------------------------------------------

cat > "$PKG/start.sh" <<'EOF'
#!/usr/bin/env bash
set -Eeuo pipefail

cd -- "$(dirname -- "$0")"

export LD_LIBRARY_PATH="$PWD/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="$PWD/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="$PWD/plugins/platforms"

# Use XCB by default; user can override this variable.
export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-xcb}"

exec "$PWD/RayDeviceSimulator" "$@"
EOF

cat > "$PKG/check_deps.sh" <<'EOF'
#!/usr/bin/env bash
set -Eeuo pipefail

cd -- "$(dirname -- "$0")"

export LC_ALL=C
export LD_LIBRARY_PATH="$PWD/lib"

errors=0

echo "System information:"
uname -smr
getconf GNU_LIBC_VERSION || true

echo
echo "Checking ELF dependencies..."

while IFS= read -r -d '' file; do

    if ! readelf -h "$file" >/dev/null 2>&1; then
        continue
    fi

    output="$(ldd "$file" 2>&1)" || {
        echo "[ERROR] $file"
        echo "$output"
        errors=$((errors + 1))
        continue
    }

    if grep -q "not found" <<< "$output"; then
        echo "[ERROR] $file"
        grep "not found" <<< "$output"
        errors=$((errors + 1))
    fi

done < <(find . -type f -print0)

echo
echo "Dependency errors: $errors"

if (( errors > 0 )); then
    exit 1
fi

echo "All ELF dependencies are resolved."
EOF

chmod +x "$PKG/start.sh" "$PKG/check_deps.sh"

cat > "$PKG/README.txt" <<'EOF'
RayDeviceSimulator Linux Release

Run:
    ./start.sh

Check runtime dependencies:
    ./check_deps.sh

Qt:
    Qt official GCC 64-bit deployment.

Notes:
    The package bundles Qt and application SDK dependencies
    where possible. System libraries, graphics drivers and
    desktop environment components may still be required.
EOF

# ------------------------------------------------------------
# 8. Collect ELF dependencies recursively
# ------------------------------------------------------------

info "[7/8] Collecting shared libraries"

export QT_LIB
export RAYVISION_LIB="$RAYVISION_ROOT/lib"
export OPENCV_INCLUDE
export OPENCV_CORE
export OPENCV_CALIB3D
export RCI_ROOT
export RCI_LIB="${RCI_ROOT:+$RCI_ROOT/lib}"

python3 - "$PKG" "$NAME" "$PATCH" <<'PY'
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

root = Path(sys.argv[1]).resolve()
app_name = sys.argv[2]
patchelf = sys.argv[3]

libdir = root / "lib"
exe = root / app_name

# SDK / Qt search paths used only during initial dependency discovery.
search_dirs = [
    os.environ.get("QT_LIB", ""),
    os.environ.get("RAYVISION_LIB", ""),
    os.environ.get("RCI_LIB", ""),
]

search_dirs += [
    str(Path(p).parent)
    for p in (
        os.environ.get("OPENCV_CORE", ""),
        os.environ.get("OPENCV_CALIB3D", ""),
    )
    if p
]

search_dirs = [p for p in search_dirs if p and Path(p).is_dir()]

initial_ld = ":".join([str(libdir)] + search_dirs)

# Keep glibc and host graphics / desktop driver libraries
# supplied by the target Linux distribution.
system_pattern = re.compile(
    r"^(libc\.so|libm\.so|libpthread\.so|libdl\.so|"
    r"librt\.so|libresolv\.so|libutil\.so|libanl\.so|"
    r"libnss_.*|ld-linux.*|linux-vdso.*|"
    r"libGL.*|libEGL.*|libOpenGL.*|libGLX.*|"
    r"libdrm.*|libgbm.*|libX11.*|libxcb.*|"
    r"libxkbcommon.*|libwayland.*|libudev.*|"
    r"libasound.*|libpulse.*|libfontconfig.*|"
    r"libfreetype.*)$"
)

def is_elf(path):
    try:
        subprocess.run(
            ["readelf", "-h", str(path)],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            check=True,
        )
        return True
    except (subprocess.CalledProcessError, FileNotFoundError):
        return False

def run_ldd(path, ld_path):
    env = os.environ.copy()
    env["LC_ALL"] = "C"
    env["LD_LIBRARY_PATH"] = ld_path

    result = subprocess.run(
        ["ldd", str(path)],
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )

    if result.returncode != 0 or "not found" in result.stdout:
        raise RuntimeError(
            f"Cannot resolve dependencies for {path}:\n{result.stdout}"
        )

    dependencies = []

    for line in result.stdout.splitlines():
        match = re.match(r"\s*(\S+)\s+=>\s+(\S+)\s+\(0x", line)
        if match:
            dependencies.append((match.group(1), match.group(2)))

    return dependencies

def scan_elfs():
    return sorted(
        p for p in root.rglob("*")
        if p.is_file() and is_elf(p)
    )

bundled = {}
system = set()

# Repeatedly scan newly copied libraries until no new dependencies appear.
while True:
    changed = False

    for file in scan_elfs():
        dependencies = run_ldd(file, initial_ld)

        for name, source in dependencies:
            if system_pattern.match(name):
                system.add(name)
                continue

            src = Path(source).resolve()

            if not src.is_file():
                raise RuntimeError(f"Library does not exist: {source}")

            if name in bundled:
                old = Path(bundled[name]).resolve()

                if old != src:
                    raise RuntimeError(
                        f"Library name conflict: {name}\n"
                        f"  Existing: {old}\n"
                        f"  New:      {src}"
                    )

                continue

            destination = libdir / name

            if destination.exists():
                raise RuntimeError(
                    f"Destination library already exists: {destination}"
                )

            shutil.copy2(src, destination)

            bundled[name] = str(src)
            changed = True

    if not changed:
        break

print(f"Collected {len(bundled)} shared libraries.")

# Set relative RPATH for the executable.
subprocess.run(
    [
        patchelf,
        "--set-rpath",
        "$ORIGIN/lib",
        str(exe),
    ],
    check=True,
)

# Libraries in lib can locate other libraries in the same directory.
for file in libdir.iterdir():
    if is_elf(file):
        subprocess.run(
            [
                patchelf,
                "--set-rpath",
                "$ORIGIN",
                str(file),
            ],
            check=True,
        )

# Plugins are located two levels below package root.
for file in (root / "plugins").rglob("*"):
    if file.is_file() and is_elf(file):
        subprocess.run(
            [
                patchelf,
                "--set-rpath",
                "$ORIGIN/../../lib",
                str(file),
            ],
            check=True,
        )

# Final verification: only package libraries and host system libraries
# are allowed to resolve dependencies.
final_ld = str(libdir)

for file in scan_elfs():
    run_ldd(file, final_ld)

(root / "dependencies.txt").write_text(
    "[Bundled libraries]\n"
    + "\n".join(sorted(bundled))
    + "\n\n[System libraries]\n"
    + "\n".join(sorted(system))
    + "\n"
)

print("ELF dependency verification passed.")
print("Dependency manifest generated.")
PY

# Final dependency verification.
"$PKG/check_deps.sh"

# ------------------------------------------------------------
# Create archive
# ------------------------------------------------------------

info "[8/8] Creating release archive"

tar -C "$WORK" \
    -czf "$WORK/$PACKAGE_NAME.tar.gz" \
    "$PACKAGE_NAME"

mv "$PKG" "$OUTPUT/$PACKAGE_NAME"
mv "$WORK/$PACKAGE_NAME.tar.gz" "$OUTPUT/$PACKAGE_NAME.tar.gz"

echo
echo "============================================================"
echo "PACKAGE SUCCESS"
echo "============================================================"
echo "Directory:"
echo "$OUTPUT/$PACKAGE_NAME"
echo
echo "Archive:"
echo "$OUTPUT/$PACKAGE_NAME.tar.gz"
echo
echo "Run:"
echo "cd $OUTPUT/$PACKAGE_NAME && ./start.sh"
echo "============================================================"
