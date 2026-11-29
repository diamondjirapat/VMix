#!/usr/bin/env bash
# Builds VMix and its tests with CMake.
#
#   ./build.sh             build (Release) into build/
#   ./build.sh --debug     Debug build into build-debug/
#   ./build.sh --clean     delete the build folder first, then build from scratch
#   ./build.sh --test      build, then run the test suites
#   ./build.sh --run       build, then (re)start VMix: a running VMix is asked to
#                          quit (it saves its session) and the new build starts
#   ./build.sh --help      this text
#
# Options combine, e.g.  ./build.sh --clean --test
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"

type=Release dir=build clean=0 test=0 run=0
for arg in "$@"; do
    case "$arg" in
        --debug)   type=Debug dir=build-debug ;;
        --clean)   clean=1 ;;
        --test)    test=1 ;;
        --run)     run=1 ;;
        -h|--help) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *)         echo "Unknown option: $arg  (see ./build.sh --help)" >&2; exit 2 ;;
    esac
done

# --- requirements -------------------------------------------------------------
fedora_packages="gcc-c++ cmake ninja-build pkgconf-pkg-config pipewire-jack-audio-connection-kit-devel \
freetype-devel fontconfig-devel libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXext-devel mesa-libGL-devel"
missing=()
for tool in cmake c++ pkg-config; do command -v "$tool" >/dev/null || missing+=("$tool"); done
if ((${#missing[@]})); then
    echo "Missing: ${missing[*]}" >&2
    echo "On Fedora: sudo dnf install $fedora_packages" >&2
    exit 1
fi
if ! pkg-config --exists jack; then
    echo "JACK development files not found (Fedora: sudo dnf install pipewire-jack-audio-connection-kit-devel)" >&2
    exit 1
fi

# --- configure + build --------------------------------------------------------
if ((clean)) && [[ -d $dir ]]; then
    echo "==> Removing $dir/"
    rm -rf -- "$dir"
fi

if [[ ! -f $dir/CMakeCache.txt ]]; then
    generator=()
    command -v ninja >/dev/null && generator=(-G Ninja)
    echo "==> Configuring ($type) in $dir/"
    cmake -S . -B "$dir" ${generator[@]+"${generator[@]}"} -DCMAKE_BUILD_TYPE="$type"
fi

echo "==> Building"
cmake --build "$dir" --parallel

exe="$PWD/$dir/VMix_artefacts/$type/VMix"
echo "==> Built $exe"

# --- tests --------------------------------------------------------------------
if ((test)); then
    failed=()
    run_test() # name, command...
    {
        local name=$1; shift
        echo; echo "==> $name"
        "$@" || failed+=("$name")
    }
    run_test "DSP tests" "$dir/VMixTests_artefacts/$type/VMixTests"
    if [[ -n ${DISPLAY:-}${WAYLAND_DISPLAY:-} ]]; then
        run_test "Editor + effect list tests" "$dir/EditorTest_artefacts/$type/EditorTest"
    else
        echo; echo "==> Editor tests skipped (they open windows: no display)"
    fi
    plugin="$dir/TestGain_artefacts/$type/VST3/TestGain.vst3"
    if [[ -e $plugin ]]; then
        run_test "VST3 hosting test" "$dir/HostTest_artefacts/$type/HostTest" "$plugin"
    fi
    echo
    if ((${#failed[@]})); then
        echo "==> FAILED: ${failed[*]}" >&2
        exit 1
    fi
    echo "==> All tests passed"
fi

# --- run ----------------------------------------------------------------------
if ((run)); then
    # A running VMix still has the previous build loaded: ask it to quit and wait.
    "$exe" --quit >/dev/null 2>&1 || true
    for _ in $(seq 100); do
        pgrep -x -u "$(id -u)" VMix >/dev/null || break
        sleep 0.1
    done
    if pgrep -x -u "$(id -u)" VMix >/dev/null; then
        echo "VMix is still running (did not quit within 10 s); not starting the new build." >&2
        exit 1
    fi
    # Detached from this terminal, so closing it doesn't quit VMix.
    setsid -f "$exe" >"$dir/vmix.log" 2>&1
    echo "==> Started VMix (output: $dir/vmix.log)"
fi
