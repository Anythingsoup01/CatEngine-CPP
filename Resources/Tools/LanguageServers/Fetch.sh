#!/usr/bin/env bash
# Downloads the language servers CatEngine's code editors use (Shader Editor, Sources) into
# Resources/Tools/LanguageServers/<server>/. Every download is checked against a pinned SHA-256.
#
#   Resources/Tools/LanguageServers/Fetch.sh            # all of them
#   Resources/Tools/LanguageServers/Fetch.sh glsl_analyzer
#
# The editor looks here first, then on PATH, so a server you already have also works.
# Re-running skips servers already at the pinned version.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

case "$(uname -s)-$(uname -m)" in
  Linux-x86_64)   PLATFORM=linux-x64 ;;
  Linux-aarch64)  PLATFORM=linux-arm64 ;;
  Darwin-x86_64)  PLATFORM=mac-x64 ;;
  Darwin-arm64)   PLATFORM=mac-arm64 ;;
  *) echo "Unsupported platform: $(uname -s) $(uname -m)" >&2; exit 1 ;;
esac

# name version url sha256   (one line per server and platform)
manifest() {
  case "$1-$PLATFORM" in
    # glsl_analyzer (GPL-3.0): https://github.com/nolanderc/glsl_analyzer
    glsl_analyzer-linux-x64)   echo "1.7.1 https://github.com/nolanderc/glsl_analyzer/releases/download/v1.7.1/x86_64-linux-musl.zip 7c929b304e0d34abf4305d07895c409861f054613c3ae4070baa7ca15c916e7a" ;;
    glsl_analyzer-linux-arm64) echo "1.7.1 https://github.com/nolanderc/glsl_analyzer/releases/download/v1.7.1/aarch64-linux-musl.zip dda05d727979c34333b86562bb706122ab95d17cd7298665e8afbaba79f76ea6" ;;
    glsl_analyzer-mac-x64)     echo "1.7.1 https://github.com/nolanderc/glsl_analyzer/releases/download/v1.7.1/x86_64-macos.zip 8025e8c765b3bd6ab1e08bf7fd096437827397d618c43de2d4e377cc3b1f16fe" ;;
    glsl_analyzer-mac-arm64)   echo "1.7.1 https://github.com/nolanderc/glsl_analyzer/releases/download/v1.7.1/aarch64-macos.zip 7f78d98e762b241f7a39dde0fed81c9e4c58766cba5a8abcf20ce03790ee1678" ;;
    # clangd (Apache-2.0 with LLVM exception): https://github.com/clangd/clangd
    clangd-linux-x64)          echo "23.1.0 https://github.com/clangd/clangd/releases/download/23.1.0/clangd-linux-23.1.0.zip e53b1a96196095faedb7642cf64964f7fb9ad4a0c1f00dd2c172a3d9dcbafdfd" ;;
    clangd-mac-x64|clangd-mac-arm64)
                               echo "23.1.0 https://github.com/clangd/clangd/releases/download/23.1.0/clangd-mac-23.1.0.zip 1082e6638223b785ca2daf0939f13afcd0bb95c84ee9a4bbaff4745365159253" ;;
    *) return 1 ;;
  esac
}

fetch() {
  local name="$1" entry version url sha dest tmp
  if ! entry="$(manifest "$name")"; then
    echo "$name: no build for $PLATFORM; install it on PATH instead" >&2
    return 0
  fi
  read -r version url sha <<<"$entry"
  dest="$HERE/$name"
  if [[ -f "$dest/VERSION" && "$(cat "$dest/VERSION")" == "$version" ]]; then
    echo "$name $version: already here"
    return 0
  fi

  echo "$name $version: downloading $url"
  tmp="$(mktemp -d)"
  trap 'rm -rf "$tmp"' RETURN
  curl -fL --retry 3 -o "$tmp/download.zip" "$url"
  echo "$sha  $tmp/download.zip" | sha256sum -c --quiet - || { echo "$name: checksum mismatch, not installed" >&2; return 1; }

  mkdir -p "$tmp/x"
  cmake -E chdir "$tmp/x" cmake -E tar xf "$tmp/download.zip"
  rm -rf "$dest"
  mkdir -p "$dest/bin"
  case "$name" in
    glsl_analyzer)
      # The zip holds bin/glsl_analyzer.
      cp "$(find "$tmp/x" -type f -name 'glsl_analyzer*' | head -n1)" "$dest/bin/"
      curl -fsSL -o "$dest/LICENSE" "https://raw.githubusercontent.com/nolanderc/glsl_analyzer/v$version/LICENSE.md"
      echo "Source: https://github.com/nolanderc/glsl_analyzer/tree/v$version" > "$dest/SOURCE"
      ;;
    clangd)
      # The zip holds clangd_<version>/{bin,lib}: clangd finds its headers in lib/ next to bin/.
      cp -R "$tmp"/x/clangd_*/. "$dest/"
      ;;
  esac
  chmod +x "$dest"/bin/* || true
  echo "$version" > "$dest/VERSION"
  echo "$name $version: installed in $dest"
}

if [[ $# -eq 0 ]]; then
  set -- glsl_analyzer clangd
fi
for server in "$@"; do
  fetch "$server"
done
