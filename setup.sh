#!/usr/bin/env bash
# Installs the venv and the named tools in tools/; a tool is only reinstalled when its version changes. Anything
# missing to install them is listed at the end.
# Usage: geckokit/setup.sh [devkit] [dolphin] [dolphin-scripting] [ghidra]
set -euo pipefail

source "$(dirname "$0")/env.sh"

missing=() noted=

# need <command> <how to get it>: false, and noted once, if it's missing
need() {
  if ! command -v "$1" > /dev/null; then
    case " $noted " in
      *" $1 "*) ;;
      *) missing+=("$1: $2") noted+=" $1" ;;
    esac
    return 1
  fi
}

# An existing venv stays on its Python
venv() {
  if [ ! -x "$tools/venv/$venv_bin/python" ]; then
    local python="${PYTHON:-$(command -v python3.12 || command -v python3 || command -v python || true)}"
    if [ -z "$python" ] || [ "$("$python" -c 'import sys; print(sys.version_info >= (3, 12))')" != True ]; then
      missing+=("Python 3.12 or newer (${python:-none found}): brew install python@3.12, or winget install \
Python.Python.3.12, or PYTHON=<its path>")
      return
    fi
    "$python" -m venv "$tools/venv"
  fi
  if ! cmp -s "$geckokit/requirements.txt" "$tools/venv/requirements.txt"; then
    "$tools/venv/$venv_bin/python" -m pip install -q -r "$geckokit/requirements.txt"
    cp "$geckokit/requirements.txt" "$tools/venv/requirements.txt"
  fi
  echo "ok: python venv"
}

# A fixed version, since another compiler makes a different DOL
devkit() {
  local version=r41-2 folder="$tools/devkitPPC" package sha256
  local url="https://wii.leseratte10.de/devkitPro/devkitPPC/r41%20%282022-05-31%29"
  # devkitPPC r41 exists for Intel Macs only
  if [ "$(uname -s)" = Darwin ] && [ "$(uname -m)" = arm64 ] && ! arch -x86_64 /usr/bin/true 2> /dev/null; then
    missing+=("Rosetta, which devkitPPC needs on this Mac: softwareupdate --install-rosetta")
    return
  fi
  if ! current "$folder" "$version"; then
    need curl "brew install curl" || return 0
    if [ -n "$windows" ]; then
      package=windows sha256=3f508fd87a6b2d288fe9a8fe62cb4bc7dae111d7c17d05fb8815d64e4cce7dc2
    else
      package=osx sha256=148a67ac1a750fe299eeda90e5bae0638edfb378fbbae2294921d3a9bbc574bf
    fi
    rm -rf "$folder"
    mkdir -p "$folder"
    fetched "$url/devkitPPC-$version-${package}_x86_64.pkg.tar.xz" "$sha256" "$tools/devkitPPC.tar.xz"
    tar -xJf "$tools/devkitPPC.tar.xz" -C "$folder" --strip-components 3 opt/devkitpro/devkitPPC
    rm "$tools/devkitPPC.tar.xz"
    echo "$version" > "$folder/version"
  fi
  echo "ok: devkitPPC $version"
}

# Portable on Windows; on the Mac the normal Dolphin is used
dolphin() {
  local version=2609
  if [ -n "$windows" ] && ! current "$tools/dolphin" "$version"; then
    need curl "winget install cURL.cURL" && need 7z "winget install 7zip.7zip" || return 0
    rm -rf "$tools/dolphin" "$tools/dolphin-tmp"
    fetched "https://dl.dolphin-emu.org/releases/$version/dolphin-$version-x64.7z" \
      1aa25785b7d4cb76259754c5fbcdd8856857b8e7bb4e523c57a8ac56665fba75 "$tools/dolphin.7z"
    7z x -y -bso0 -bsp0 -o"$(native_path "$tools/dolphin-tmp")" "$tools/dolphin.7z"
    mv "$tools/dolphin-tmp/Dolphin-x64" "$tools/dolphin"
    rm -rf "$tools/dolphin-tmp" "$tools/dolphin.7z"
    touch "$tools/dolphin/portable.txt"
    echo "$version" > "$tools/dolphin/version"
  fi
  if [ -n "$windows" ]; then
    echo "ok: Dolphin $version"
  elif [ -x "$dolphin" ]; then
    echo "ok: Dolphin (your own, in /Applications)"
  else
    echo "no Dolphin in /Applications, which run and lan play use: brew install --cask dolphin" >&2
  fi
}

# Felk's Dolphin with Python scripting, built from ultra-gc/dolphin-scripting, which adds an SD card that reads, writes
# and waits like a slow one, and reads across two pages with the MMU on (mac6, win1)
dolphin_scripting() {
  local tag=scripting-preview4 folder="$tools/dolphin-scripting" recipe version=scripting-preview4-mac6 ok=1
  [ -z "$windows" ] || version=$tag-win1
  if current "$folder" "$version"; then
    echo "ok: Dolphin $version (scripting)"
    return
  fi
  if [ -n "$windows" ]; then
    local vswhere="/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe"
    need git "winget install Git.Git" || ok=
    if [ -z "$("$vswhere" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property \
      installationPath 2> /dev/null)" ]; then
      missing+=("Visual Studio with \"Desktop development with C++\", which builds the scripting Dolphin: add the \
workload in the Visual Studio Installer (visualstudio.microsoft.com)")
      ok=
    fi
    [ -n "$ok" ] || return 0
  else
    local command formula
    need brew "Homebrew, from brew.sh" || ok=
    need git "xcode-select --install" || ok=
    for command in cmake ninja pkg-config; do
      need "$command" "brew install $command" || ok=
    done
    for formula in qt libusb; do
      if [ -n "$ok" ] && [ ! -d "$(brew --prefix "$formula")/lib" ]; then
        missing+=("$formula: brew install $formula")
        ok=
      fi
    done
    [ -n "$ok" ] || return 0
  fi
  local script=build-macos.sh
  [ -z "$windows" ] || script=build-windows.sh
  recipe="$workspace/dolphin-scripting"
  if [ ! -x "$recipe/$script" ]; then
    recipe="$tools/dolphin-scripting-recipe"
    rm -rf "$recipe"
    git clone -q --depth 1 https://github.com/ultra-gc/dolphin-scripting.git "$recipe"
  fi
  if [ ! -x "$recipe/$script" ]; then
    missing+=("dolphin-scripting with $script, which builds the scripting Dolphin: clone it next to this repository")
    return 0
  fi
  rm -rf "$folder"
  mkdir -p "$folder"
  "$recipe/$script" "$tag" "$folder"
  echo "ok: Dolphin $version (scripting)"
}

unzipped() {
  if [ -n "$windows" ]; then
    7z x -y -bso0 -bsp0 -o"$(native_path "$2")" "$1"
  else
    unzip -q "$1" -d "$2"
  fi
  rm "$1"
}

java_major() {
  "$1/bin/java" -version 2>&1 | head -n 1 | sed -E 's/[^"]*"([0-9]+).*/\1/'
}

# Ghidra with Cuyler's GameCube Loader. On Apple Silicon the decompiler is built here, as the release only has one for
# Intel.
ghidra() {
  local version=12.1 loader=1.3.1 folder="$tools/ghidra" jdk="" home ghidra_home properties
  local releases=https://github.com/NationalSecurityAgency/ghidra/releases/download
  local loaders=https://github.com/Cuyler36/Ghidra-GameCube-Loader/releases/download
  local candidates=("${JAVA_HOME:-}")
  if [ -n "$windows" ]; then
    candidates+=("/c/Program Files/Microsoft"/jdk-21* "/c/Program Files/Eclipse Adoptium"/jdk-21*)
  else
    candidates+=("$(/usr/libexec/java_home -v 21+ 2> /dev/null || true)"
      /opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home
      /usr/local/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home)
  fi
  for home in "${candidates[@]}"; do
    if [ -n "$home" ] && [ -x "$home/bin/java" ] && [ "$(java_major "$home")" -ge 21 ]; then
      jdk="$home"
      break
    fi
  done
  if [ -z "$jdk" ]; then
    missing+=("a JDK 21, which Ghidra $version needs: brew install openjdk@21, or winget install \
Microsoft.OpenJDK.21, or JAVA_HOME=<its path>")
    return
  fi
  need curl "brew install curl" || return 0
  if ! current "$folder" "$version"; then
    rm -rf "$folder"
    mkdir -p "$folder"
    fetched "$releases/Ghidra_${version}_build/ghidra_${version}_PUBLIC_20260513.zip" \
      aa5cbcbbf48f41ca185fce900e19592f1ade4cd5994eb6e0ede468dac8a6f302 "$tools/ghidra.zip"
    unzipped "$tools/ghidra.zip" "$folder"
    echo "$version" > "$folder/version"
  fi
  ghidra_home="$folder/ghidra_${version}_PUBLIC"
  if ! current "$ghidra_home/Ghidra/Extensions/GameCubeLoader" "$loader"; then
    rm -rf "$ghidra_home/Ghidra/Extensions/GameCubeLoader"
    fetched "$loaders/$loader/GameCubeLoader-1.3.0-921504c-Ghidra_$version.zip" \
      9892f28fc1e7f19bb3fcec7cfb4ad2ab7504503b571d93de8b142a6f7bec8ed0 "$tools/gamecube-loader.zip"
    unzipped "$tools/gamecube-loader.zip" "$ghidra_home/Ghidra/Extensions"
    echo "$loader" > "$ghidra_home/Ghidra/Extensions/GameCubeLoader/version"
  fi
  properties="$ghidra_home/support/launch.properties"
  sed -i.bak "s|^JAVA_HOME_OVERRIDE=.*|JAVA_HOME_OVERRIDE=$(native_path "$jdk")|" "$properties"
  rm "$properties.bak"
  if [ "$(uname -s)" = Darwin ] && [ "$(uname -m)" = arm64 ] \
    && [ ! -x "$ghidra_home/Ghidra/Features/Decompiler/build/os/mac_arm_64/decompile" ]; then
    # Needs Xcode's C compiler (xcode-select --install)
    (cd "$ghidra_home/support/gradle" && JAVA_HOME="$jdk" ./gradlew -q buildNatives)
  fi
  echo "ok: Ghidra $version with the GameCube Loader $loader (JDK $(java_major "$jdk"))"
}

mkdir -p "$tools"
# Pushing a new geckokit pointer pushes that geckokit commit first
if [ -f "$root/.gitmodules" ] && command -v git > /dev/null; then
  git -C "$root" config push.recurseSubmodules on-demand
fi
venv
for tool in "$@"; do
  case "$tool" in
    devkit|dolphin|ghidra) "$tool" ;;
    dolphin-scripting) dolphin_scripting ;;
    *) echo "unknown tool: $tool" >&2; exit 1 ;;
  esac
done
if [ ${#missing[@]} -gt 0 ]; then
  printf 'missing %s\n' "${missing[@]}" >&2
  exit 1
fi
