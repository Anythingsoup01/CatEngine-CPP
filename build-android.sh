#!/usr/bin/env bash
# ---------------------------------------------------------------------------------------------
# Builds CatEngine's player for Android: build-android/<abi>/, what CatBuild-Android packs into
# a game's APK (CatRuntime/libCatRuntime.so: the engine and the player; Physics/: the physics
# engines; CatScriptCore/libCatScriptCore.so: what games' scripts link to). CatHub runs it when an engine is installed with the Android build platform.
#
#   ./build-android.sh                    every ABI (arm64-v8a, x86_64)
#   ./build-android.sh arm64-v8a          one
#
# It needs the Android NDK, found like CatBuild-Android finds it: $ANDROID_NDK_HOME,
# $ANDROID_NDK_ROOT, else the newest in <SDK>/ndk ($ANDROID_HOME, $ANDROID_SDK_ROOT, ~/Android/Sdk).
# What the NDK hasn't it downloads once into build-android/.sources: libffi (built into
# build-android/<abi>/deps), yaml-cpp (built with the engine; the desktop build uses the
# system's), GLFW's headers (the engine's GLFW calls are answered by its Android shim), and
# Khronos's OpenXR loader for Android with its headers (build-android/<abi>/deps/openxr: what the
# OpenXR package's scripts build and link against for Meta Quest, and what the APK ships).
#
# Options (or the environment variables after them):
#   --debug         a debug build (default: release)
#   --jobs N        parallel build jobs (default: 75% of the cores)       JOBS
#   --clean         start each ABI's build over
# ---------------------------------------------------------------------------------------------
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_TYPE="Release"
CORES="$(nproc 2>/dev/null || echo 4)"
JOBS="${JOBS:-$(( CORES * 3 / 4 > 0 ? CORES * 3 / 4 : 1 ))}"
CLEAN=0
ABIS=()
MIN_SDK=29 # Android 10 (CatBuild-Android's minimum)
FFI_VERSION=3.4.6
YAML_VERSION=0.8.0
GLFW_VERSION=3.4
OPENXR_VERSION=1.1.65

while [[ $# -gt 0 ]]; do
  case "$1" in
    arm64-v8a|x86_64) ABIS+=("$1") ;;
    --debug) BUILD_TYPE="Debug" ;;
    --jobs) JOBS="$2"; shift ;;
    --clean) CLEAN=1 ;;
    -h|--help) sed -n '2,19p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "Unknown option: $1 (see --help)" >&2; exit 2 ;;
  esac
  shift
done
[[ ${#ABIS[@]} -gt 0 ]] || ABIS=(arm64-v8a x86_64)

say() { printf '\033[1;36m==>\033[0m %s\n' "$*"; }
fail() { printf '\033[1;31m==>\033[0m %s\n' "$*" >&2; exit 1; }

# ---- The NDK ----
find_ndk() {
  for dir in "${ANDROID_NDK_HOME:-}" "${ANDROID_NDK_ROOT:-}"; do
    [[ -n "$dir" && -f "$dir/build/cmake/android.toolchain.cmake" ]] && { echo "$dir"; return; }
  done
  for sdk in "${ANDROID_HOME:-}" "${ANDROID_SDK_ROOT:-}" "$HOME/Android/Sdk"; do
    [[ -n "$sdk" && -d "$sdk/ndk" ]] || continue
    local newest
    newest="$(ls -1 "$sdk/ndk" | sort -V | tail -n1)"
    [[ -n "$newest" && -f "$sdk/ndk/$newest/build/cmake/android.toolchain.cmake" ]] && { echo "$sdk/ndk/$newest"; return; }
  done
}
NDK="$(find_ndk)"
[[ -n "$NDK" ]] || fail "No Android NDK: install one with Android Studio's SDK Manager (SDK Tools > NDK), or set ANDROID_NDK_HOME"
case "$(uname -s)" in
  Linux) HOST_TAG=linux-x86_64 ;;
  Darwin) HOST_TAG=darwin-x86_64 ;;
  *) HOST_TAG=windows-x86_64 ;;
esac
TOOLCHAIN="$NDK/toolchains/llvm/prebuilt/$HOST_TAG"
command -v cmake >/dev/null || fail "cmake isn't installed"
command -v unzip >/dev/null || fail "unzip isn't installed (the OpenXR loader comes as an archive)"
say "NDK: $NDK"

triple() { case "$1" in arm64-v8a) echo aarch64-linux-android ;; x86_64) echo x86_64-linux-android ;; esac; }

# ---- libffi (Capybara's: scripts' methods are called through it) ----
build_ffi() {
  local abi="$1" prefix="$2" host
  host="$(triple "$abi")"
  [[ -f "$prefix/lib/libffi.a" ]] && return
  say "libffi $FFI_VERSION for $abi"
  local src="$ROOT/build-android/.sources/libffi-$FFI_VERSION"
  if [[ ! -d "$src" ]]; then
    mkdir -p "$ROOT/build-android/.sources"
    local tarball="$ROOT/build-android/.sources/libffi-$FFI_VERSION.tar.gz"
    curl -fsSL -o "$tarball" "https://github.com/libffi/libffi/releases/download/v$FFI_VERSION/libffi-$FFI_VERSION.tar.gz" ||
      fail "Couldn't download libffi"
    tar -xzf "$tarball" -C "$ROOT/build-android/.sources"
  fi
  local work="$ROOT/build-android/$abi/libffi-build"
  rm -rf "$work" && mkdir -p "$work"
  (
    cd "$work"
    CC="$TOOLCHAIN/bin/$host$MIN_SDK-clang" CXX="$TOOLCHAIN/bin/$host$MIN_SDK-clang++" \
      AR="$TOOLCHAIN/bin/llvm-ar" RANLIB="$TOOLCHAIN/bin/llvm-ranlib" STRIP="$TOOLCHAIN/bin/llvm-strip" \
      CFLAGS="-fPIC -O2" \
      "$src/configure" --host="$host" --prefix="$prefix" --enable-static --disable-shared \
      --disable-docs --disable-multi-os-directory >configure.log 2>&1 || { tail -20 configure.log; exit 1; }
    make -j"$JOBS" >make.log 2>&1 || { tail -30 make.log; exit 1; }
    make install >>make.log 2>&1
  ) || fail "libffi didn't build for $abi"
  rm -rf "$work"
}

# ---- yaml-cpp (the engine reads and writes YAML with it): its source, built with the engine ----
fetch_yaml() {
  local src="$ROOT/build-android/.sources/yaml-cpp-$YAML_VERSION"
  if [[ ! -f "$src/CMakeLists.txt" ]]; then
    say "yaml-cpp $YAML_VERSION"
    mkdir -p "$ROOT/build-android/.sources"
    local tarball="$ROOT/build-android/.sources/yaml-cpp-$YAML_VERSION.tar.gz"
    curl -fsSL -o "$tarball" "https://github.com/jbeder/yaml-cpp/archive/refs/tags/$YAML_VERSION.tar.gz" ||
      fail "Couldn't download yaml-cpp"
    rm -rf "$src"
    tar -xzf "$tarball" -C "$ROOT/build-android/.sources" || fail "Couldn't unpack yaml-cpp"
  fi
  YAML_SOURCE="$src"
}
fetch_yaml

# ---- GLFW's headers only: Platform/Android/AndroidGLFW.cpp implements what the engine calls ----
fetch_glfw() {
  local src="$ROOT/build-android/.sources/glfw-$GLFW_VERSION"
  if [[ ! -f "$src/include/GLFW/glfw3.h" ]]; then
    say "GLFW $GLFW_VERSION headers"
    mkdir -p "$ROOT/build-android/.sources"
    local tarball="$ROOT/build-android/.sources/glfw-$GLFW_VERSION.tar.gz"
    curl -fsSL -o "$tarball" "https://github.com/glfw/glfw/archive/refs/tags/$GLFW_VERSION.tar.gz" ||
      fail "Couldn't download GLFW"
    rm -rf "$src"
    tar -xzf "$tarball" -C "$ROOT/build-android/.sources" "glfw-$GLFW_VERSION/include" || fail "Couldn't unpack GLFW"
  fi
  GLFW_INCLUDE="$src/include"
}
fetch_glfw

# ---- The OpenXR loader for Android (Khronos's, from Maven Central) ----
fetch_openxr() {
  local src="$ROOT/build-android/.sources/openxr-$OPENXR_VERSION"
  if [[ ! -f "$src/prefab/modules/headers/include/openxr/openxr.h" ]]; then
    say "OpenXR loader $OPENXR_VERSION"
    mkdir -p "$src"
    local aar="$ROOT/build-android/.sources/openxr_loader_for_android-$OPENXR_VERSION.aar"
    curl -fsSL -o "$aar" "https://repo1.maven.org/maven2/org/khronos/openxr/openxr_loader_for_android/$OPENXR_VERSION/openxr_loader_for_android-$OPENXR_VERSION.aar" ||
      fail "Couldn't download the OpenXR loader"
    (cd "$src" && unzip -qo "$aar" 'prefab/modules/headers/include/*' 'prefab/modules/openxr_loader/libs/*') ||
      fail "Couldn't unpack the OpenXR loader"
  fi
  OPENXR_SOURCE="$src"
}
fetch_openxr
install_openxr() {
  local abi="$1" to="$2"
  mkdir -p "$to/include" "$to/lib"
  cp -r "$OPENXR_SOURCE/prefab/modules/headers/include/openxr" "$to/include/"
  cp "$OPENXR_SOURCE/prefab/modules/openxr_loader/libs/android.$abi/libopenxr_loader.so" "$to/lib/"
}

# ---- The engine ----
for abi in "${ABIS[@]}"; do
  out="$ROOT/build-android/$abi"
  [[ $CLEAN -eq 1 ]] && rm -rf "$out"
  mkdir -p "$out"
  build_ffi "$abi" "$out/deps"
  install_openxr "$abi" "$out/deps/openxr"
  say "CatEngine for Android $abi ($BUILD_TYPE)"
  cmake -S "$ROOT" -B "$out" \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$abi" -DANDROID_PLATFORM="android-$MIN_SDK" -DANDROID_STL=c++_shared \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" -DCAPYBARA_FFI_DIR="$out/deps" -DCE_YAML_SOURCE_DIR="$YAML_SOURCE" \
    -DCE_GLFW_INCLUDE_DIR="$GLFW_INCLUDE" \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DCATPHYSICS_BUILD_TESTS=OFF >/dev/null
  cmake --build "$out" --target CatRuntime CatScriptCore -j"$JOBS"
  say "Built: $out/CatRuntime/libCatRuntime.so"
done
