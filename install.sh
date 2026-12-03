#!/usr/bin/env bash
# ---------------------------------------------------------------------------------------------
# CatEngine installer: downloads CatEngine (with its submodules: CatModules, CatPhysics, the
# physics engines...), builds it, and puts a `cateditor` command and a desktop entry on your system.
# The same script updates and reinstalls it.
#
#   ./install.sh                  install (or finish an install)          [default]
#   ./install.sh update           pull the latest source and rebuild
#   ./install.sh reinstall        rebuild from scratch (a clean build directory)
#   ./install.sh uninstall        remove the command and desktop entry (--purge: the source too)
#   ./install.sh status           where it is, which version, whether it's built
#   ./install.sh launcher         (re)write the `cateditor` command and desktop entry only
#   ./install.sh deps             install the system packages it needs (asks for sudo)
#
# Without a copy at hand:
#   curl -fsSL https://raw.githubusercontent.com/Anythingsoup01/CatEngine-CPP/main/install.sh | bash
#
# Options (or the environment variables after them):
#   --home DIR      where the source and build live      CATENGINE_HOME (~/.local/share/CatEngine)
#   --bin DIR       where `cateditor` goes                CATENGINE_BIN  (~/.local/bin)
#   --repo URL      the repository                        CATENGINE_REPO
#   --branch NAME   the branch to follow                  CATENGINE_BRANCH (main)
#   --debug         a debug build (default: release)
#   --jobs N        parallel build jobs (default: 75% of the cores)
#   --purge         (uninstall) also delete the source and build
# ---------------------------------------------------------------------------------------------
set -euo pipefail

CATENGINE_HOME="${CATENGINE_HOME:-$HOME/.local/share/CatEngine}"
CATENGINE_BIN="${CATENGINE_BIN:-$HOME/.local/bin}"
CATENGINE_REPO="${CATENGINE_REPO:-https://github.com/Anythingsoup01/CatEngine-CPP}"
CATENGINE_BRANCH="${CATENGINE_BRANCH:-main}"
BUILD_TYPE="Release"
CORES="$(nproc 2>/dev/null || echo 4)"
JOBS=$(( CORES * 3 / 4 > 0 ? CORES * 3 / 4 : 1 )) # (the rest keep the computer usable)
PURGE=0
EXTRA_CMAKE=()
COMMAND="install"

while [[ $# -gt 0 ]]; do
  case "$1" in
    install|update|reinstall|uninstall|status|deps|launcher) COMMAND="$1" ;;
    --home) CATENGINE_HOME="$2"; shift ;;
    --bin) CATENGINE_BIN="$2"; shift ;;
    --repo) CATENGINE_REPO="$2"; shift ;;
    --branch) CATENGINE_BRANCH="$2"; shift ;;
    --debug) BUILD_TYPE="Debug" ;;
    --jobs) JOBS="$2"; shift ;;
    --purge) PURGE=1 ;;
    -h|--help) sed -n '2,30p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "Unknown option: $1 (see --help)" >&2; exit 2 ;;
  esac
  shift
done

SOURCE="$CATENGINE_HOME/source"
BUILD="$SOURCE/build"
LAUNCHER="$CATENGINE_BIN/cateditor"
SELF="$SOURCE/install.sh" # (what to run later: $0 is just "bash" when this came through curl)
DESKTOP="${XDG_DATA_HOME:-$HOME/.local/share}/applications/CatEngine.desktop"

say() { printf '\033[1;36m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m==>\033[0m %s\n' "$*" >&2; }
fail() { printf '\033[1;31m==>\033[0m %s\n' "$*" >&2; exit 1; }

# ---- Dependencies ----------------------------------------------------------------------------

# The system packages, by distribution family.
packages() {
  if command -v pacman >/dev/null; then
    echo "pacman -S --needed base-devel cmake git pkgconf glfw yaml-cpp libffi protobuf openssl vulkan-headers vulkan-icd-loader shaderc mesa gtk3 openxr"
  elif command -v apt-get >/dev/null; then
    echo "apt-get install -y build-essential cmake git pkg-config libglfw3-dev libyaml-cpp-dev libffi-dev libprotobuf-dev protobuf-compiler libssl-dev libvulkan-dev libshaderc-dev libgl-dev libgtk-3-dev libopenxr-dev"
  elif command -v dnf >/dev/null; then
    echo "dnf install -y gcc-c++ cmake git pkgconf glfw-devel yaml-cpp-devel libffi-devel protobuf-devel protobuf-compiler openssl-devel vulkan-loader-devel vulkan-headers libshaderc-devel mesa-libGL-devel gtk3-devel openxr-devel"
  elif command -v zypper >/dev/null; then
    echo "zypper install -y gcc-c++ cmake git pkg-config libglfw-devel yaml-cpp-devel libffi-devel protobuf-devel libopenssl-devel vulkan-devel shaderc-devel Mesa-libGL-devel gtk3-devel openxr-devel"
  fi
}

check_tools() {
  local missing=()
  for tool in git cmake g++; do
    command -v "$tool" >/dev/null || missing+=("$tool")
  done
  if [[ ${#missing[@]} -gt 0 ]]; then
    warn "Missing: ${missing[*]}"
    local cmd; cmd="$(packages)"
    [[ -n "$cmd" ]] && warn "Install what CatEngine needs with:  $SELF deps   (runs: sudo $cmd)"
    fail "Install those first."
  fi
  # The build asks for a recent CMake (see CMakeLists.txt).
  local want have
  want="$(grep -oE 'cmake_minimum_required\(VERSION [0-9.]+' "$SOURCE/CMakeLists.txt" 2>/dev/null | grep -oE '[0-9.]+$' || true)"
  have="$(cmake --version | head -1 | grep -oE '[0-9]+(\.[0-9]+)+')"
  if [[ -n "$want" && "$(printf '%s\n%s\n' "$want" "$have" | sort -V | head -1)" != "$want" ]]; then
    fail "CMake $have is older than the $want CatEngine needs."
  fi
}

install_deps() {
  local cmd; cmd="$(packages)"
  [[ -z "$cmd" ]] && fail "I don't know this distribution's package manager: install a C++20 compiler, CMake, git, pkg-config, GLFW, yaml-cpp, libffi, protobuf, OpenSSL, Vulkan (headers and loader), shaderc, OpenGL, GTK 3 and the OpenXR loader yourself."
  say "Installing the system packages (sudo $cmd)"
  # shellcheck disable=SC2086
  sudo $cmd
}

# ---- Source ----------------------------------------------------------------------------------

fetch() {
  if [[ -d "$SOURCE/.git" ]]; then
    return
  fi
  say "Downloading CatEngine into $SOURCE"
  mkdir -p "$CATENGINE_HOME"
  git clone --branch "$CATENGINE_BRANCH" "$CATENGINE_REPO" "$SOURCE"
  submodules
}

submodules() {
  say "Fetching submodules (CatModules, CatPhysics, the physics engines...)"
  # (shallow where the .gitmodules says so: the engines are large)
  git -C "$SOURCE" submodule sync --recursive
  git -C "$SOURCE" submodule update --init --recursive --jobs 4
}

update_source() {
  [[ -d "$SOURCE/.git" ]] || fail "No CatEngine at $SOURCE: run the installer first."
  if [[ -n "$(git -C "$SOURCE" status --porcelain --untracked-files=no)" ]]; then
    fail "There are local changes in $SOURCE: commit or stash them first (git -C '$SOURCE' stash)."
  fi
  say "Updating the source ($CATENGINE_BRANCH)"
  git -C "$SOURCE" fetch origin "$CATENGINE_BRANCH"
  git -C "$SOURCE" checkout -q "$CATENGINE_BRANCH"
  git -C "$SOURCE" merge --ff-only "origin/$CATENGINE_BRANCH"
  submodules
}

# ---- Build -----------------------------------------------------------------------------------

build() {
  check_tools
  say "Configuring ($BUILD_TYPE)"
  cmake -S "$SOURCE" -B "$BUILD" -DCMAKE_BUILD_TYPE="$BUILD_TYPE" "${EXTRA_CMAKE[@]}"
  say "Building with $JOBS jobs (the first build takes a while: three physics engines)"
  cmake --build "$BUILD" -j "$JOBS"
  # The script core (scripts link it) and every module and physics engine.
  cmake --build "$BUILD" -j "$JOBS" --target CatScriptCore CatModules CatPhysics
}

# ---- The command and desktop entry -------------------------------------------------------------

install_launcher() {
  mkdir -p "$CATENGINE_BIN" "$(dirname "$DESKTOP")"
  # The editor finds its files (Resources, the script core, modules) from its working directory:
  # the launcher starts it in the source tree, with any file arguments made absolute first.
  cat > "$LAUNCHER" <<EOF
#!/usr/bin/env bash
# CatEngine's editor (installed by install.sh: '$SOURCE/install.sh update' updates it).
args=()
for arg in "\$@"; do
  if [[ "\$arg" != -* && -e "\$arg" ]]; then args+=("\$(realpath "\$arg")"); else args+=("\$arg"); fi
done
cd "$SOURCE" && exec "$BUILD/CatEditor/CatEditor" "\${args[@]}"
EOF
  chmod +x "$LAUNCHER"
  cat > "$DESKTOP" <<EOF
[Desktop Entry]
Type=Application
Name=CatEngine
Comment=CatEngine editor
Exec=$LAUNCHER %f
Icon=$SOURCE/Resources/Icons/SceneIcon.png
Terminal=false
Categories=Development;IDE;Game;
EOF
  say "Installed: run 'cateditor' (or CatEngine from your applications menu)"
  case ":$PATH:" in
    *":$CATENGINE_BIN:"*) ;;
    *) warn "$CATENGINE_BIN isn't on your PATH: add  export PATH=\"$CATENGINE_BIN:\$PATH\"  to your shell's profile." ;;
  esac
}

status() {
  if [[ ! -d "$SOURCE/.git" ]]; then
    echo "Not installed (would go in $SOURCE)."
    return
  fi
  echo "Source:   $SOURCE ($(git -C "$SOURCE" rev-parse --abbrev-ref HEAD) @ $(git -C "$SOURCE" log -1 --format='%h %s'))"
  if [[ -x "$BUILD/CatEditor/CatEditor" ]]; then
    echo "Built:    $BUILD/CatEditor/CatEditor ($(date -r "$BUILD/CatEditor/CatEditor" '+%Y-%m-%d %H:%M'))"
    echo "Physics:  $(ls "$BUILD/Physics"/*.physics 2>/dev/null | xargs -n1 basename 2>/dev/null | sed 's/\.physics$//' | tr '\n' ' ')"
    echo "Modules:  $(ls "$BUILD/Modules"/*.module 2>/dev/null | xargs -n1 basename 2>/dev/null | sed 's/\.module$//' | tr '\n' ' ')"
  else
    echo "Built:    no"
  fi
  [[ -x "$LAUNCHER" ]] && echo "Command:  $LAUNCHER" || echo "Command:  not installed"
  if git -C "$SOURCE" fetch -q origin "$CATENGINE_BRANCH" 2>/dev/null; then
    local behind; behind="$(git -C "$SOURCE" rev-list --count "HEAD..origin/$CATENGINE_BRANCH")"
    [[ "$behind" -gt 0 ]] && echo "Updates:  $behind new commit(s): '$SELF update'" || echo "Updates:  up to date"
  fi
}

uninstall() {
  rm -f "$LAUNCHER" "$DESKTOP"
  say "Removed the 'cateditor' command and the desktop entry"
  if [[ "$PURGE" -eq 1 ]]; then
    rm -rf "$CATENGINE_HOME"
    say "Removed $CATENGINE_HOME"
  else
    echo "The source and build are still in $CATENGINE_HOME ('$SELF uninstall --purge' removes them)."
  fi
}

case "$COMMAND" in
  deps) install_deps ;;
  install) fetch; build; install_launcher ;;
  update) update_source; build; install_launcher ;;
  reinstall)
    [[ -d "$SOURCE/.git" ]] || fetch
    say "Removing the old build"
    rm -rf "$BUILD"
    build
    install_launcher
    ;;
  uninstall) uninstall ;;
  status) status ;;
  launcher) install_launcher ;;
esac
