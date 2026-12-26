# Sourced by a game repo's script. tools/, iso/ and reference/ are in the repo, or shared from the parent folder if it
# has a tools/, or from GAMECUBE_HOME.
geckokit="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$geckokit/.." && pwd)"
if [ -n "${GAMECUBE_HOME:-}" ]; then
  workspace="$GAMECUBE_HOME"
elif [ -d "$root/../tools" ]; then
  workspace="$(cd "$root/.." && pwd)"
else
  workspace="$root"
fi
tools="$workspace/tools"
iso="$workspace/iso"
reference="$workspace/reference"
build="$root/build"

# Dolphin, its user folder and DolphinTool
case "$(uname -s)" in
  MINGW*|MSYS*)
    windows=1
    venv_bin=Scripts
    dolphin="$tools/dolphin/Dolphin.exe"
    dolphin_user="$tools/dolphin/User"
    dolphin_tool="$tools/dolphin/DolphinTool.exe" ;;
  *)
    windows=
    venv_bin=bin
    dolphin=/Applications/Dolphin.app/Contents/MacOS/Dolphin
    dolphin_user="$HOME/Library/Application Support/Dolphin"
    dolphin_tool="$tools/dolphin-scripting/dolphin-tool" ;;
esac

# 7-Zip where winget installs it, which isn't on Git Bash's path
if [ -n "$windows" ] && ! command -v 7z > /dev/null && [ -x "/c/Program Files/7-Zip/7z.exe" ]; then
  PATH="$PATH:/c/Program Files/7-Zip"
fi

# Git Bash doesn't convert a path with [ ] in it for a Windows program
native_path() {
  if [ -n "$windows" ]; then
    cygpath -m "$1"
  else
    echo "$1"
  fi
}

export GECKOKIT_TOOLS="$(native_path "$tools")"
export GECKOKIT_CACHE="$(native_path "$build/cache")"    # geckokit/cache.py

# The venv's Python, with geckokit on its path
py() {
  PYTHONUTF8=1 PYTHONPATH="$(native_path "$geckokit")" PYTHONPYCACHEPREFIX="$(native_path "$build/pycache")" \
    "$tools/venv/$venv_bin/python" "$@"
}

md5_of() {
  if command -v md5sum > /dev/null; then
    md5sum "$1" | cut -c 1-32
  else
    md5 -q "$1"
  fi
}

sha256_of() {
  if command -v sha256sum > /dev/null; then
    sha256sum "$1" | cut -c 1-64
  else
    shasum -a 256 "$1" | cut -c 1-64
  fi
}

# fetched <url> <sha256> <file>
fetched() {
  curl -sSfL -o "$3" "$1"
  if [ "$(sha256_of "$3")" != "$2" ]; then
    rm -f "$3"
    echo "unexpected file at $1" >&2
    exit 1
  fi
}

# current <folder> <version>: whether the folder has that version (its version file is written last)
current() {
  [ -f "$1/version" ] && [ "$(cat "$1/version")" = "$2" ]
}

# check_iso <iso> <md5>: only rehashes when the file changed
check_iso() {
  local checked="$build/$(basename "$1").checked"
  if [ ! -f "$1" ]; then
    mkdir -p "$(dirname "$1")"
    echo "put your Redump ISO at $1 (MD5 $2)" >&2
    exit 1
  fi
  if [ "$1" -nt "$checked" ]; then
    if [ "$(md5_of "$1")" != "$2" ]; then
      echo "not the Redump ISO: $1 (expected MD5 $2)" >&2
      exit 1
    fi
    mkdir -p "$build"
    touch "$checked"
  fi
}

# fetch_reference <owner/repo>:<folder> ...: shallow-clones a decompilation or similar into reference/
fetch_reference() {
  local entry repo dir
  mkdir -p "$reference"
  for entry in "$@"; do
    repo="${entry%%:*}" dir="${entry#*:}"
    if [ ! -d "$reference/$dir" ]; then
      git clone -q --depth 1 "https://github.com/$repo.git" "$reference/$dir"
    fi
    git -C "$reference/$dir" submodule update -q --init --depth 1
    echo "ok: $repo ($(git -C "$reference/$dir" log -1 --format=%cs))"
  done
}

# stale <stamp> <path> ...: whether a path is newer than stamp. A missing path stops the build, so a misspelled input
# can't drop out of the check
stale() {
  local path
  for path in "${@:2}"; do
    if [ ! -e "$path" ]; then
      echo "stale: no $path" >&2
      exit 1
    fi
  done
  [ ! -f "$1" ] || [ -n "$(find "${@:2}" -newer "$1" -print -quit)" ]
}

no_debug_build() {
  if [ -n "${GECKOKIT_DEBUG:-}" ]; then
    echo "GECKOKIT_DEBUG is set: unset it for a release" >&2
    exit 1
  fi
}

# dolphin_settings <ini> <user folder>
dolphin_settings() {
  mkdir -p "$2/GameSettings"
  cp "$1" "$2/GameSettings/"
}

# release_name <iso> <version>: "<title> v<version> [<game ID>]"
release_name() {
  local name
  name="$(basename "$1" .iso)"
  echo "${name% *} v$2 ${name##* }"
}

# publish_iso <iso> <version> <out folder>: copies the ISO to every folder in PUBLISH (separated by ;) and deletes the
# test builds there and in the out folder
publish_iso() {
  local name release destination destinations=()
  name="$(basename "$1" .iso)"
  release="$build/$(release_name "$1" "$2").trim.iso"
  ln -f "$1" "$release"
  IFS=';' read -r -a destinations <<< "${PUBLISH:-}"
  if [ ${#destinations[@]} -eq 0 ]; then
    echo "set PUBLISH to the folders to publish to (separated by ;); the build is in $release" >&2
  fi
  for destination in ${destinations[@]+"${destinations[@]}"}; do
    if [ -d "$destination" ]; then
      find "$destination" -maxdepth 1 -type f -name "${name% *} v* test *.rvz" -delete
      cp "$release" "$destination/"
      echo "ok: $destination/$(basename "$release")"
    else
      echo "not found, skipped: $destination" >&2
    fi
  done
  find "$3" -maxdepth 1 -type f -name "${name% *} v* test *.rvz" -delete
}

# test_rvz <iso> <version> <out folder>: a numbered RVZ in TEST_BUILDS, replacing the older ones
test_rvz() {
  local folder="${TEST_BUILDS:?set TEST_BUILDS, the folder for test builds}" name number rvz
  [ -d "$folder" ] || { echo "not found: $folder" >&2; exit 1; }
  name="$(basename "$1" .iso)"
  number=$(( $(cat "$3/test_number" 2> /dev/null || echo 0) + 1 ))
  echo "$number" > "$3/test_number"
  rvz="${name% *} v$2 test $number ${name##* }.rvz"
  "$dolphin_tool" convert -i "$(native_path "$1")" -o "$(native_path "$3/$rvz")" -f rvz -c zstd -l 5 -b 131072
  find "$folder" "$3" -maxdepth 1 -type f -name "${name% *} v* test *.rvz" ! -name "* test $number *" -delete
  cp "$3/$rvz" "$folder/"
  echo "ok: $folder/$rvz"
}
