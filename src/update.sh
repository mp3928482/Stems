#!/bin/bash
# Installs a release of Stems, for the app's Update button and `stems update`:
#
#     update.sh REPOSITORY [TAG] [FOLDER] [pause]
#
# TAG is the newest release unless it's given. Everything happens in a clone
# of its own in FOLDER (Stems' data folder), never in a checkout someone works
# in. makepkg asks for the sudo password itself. Until its last step the
# installed Stems stays as it was. Also sent over ssh, to computers whose Stems
# is too old to have it.
set -uo pipefail

repository=$1
tag=${2:-}
folder=${3:-}
[ -n "$folder" ] || folder="${XDG_DATA_HOME:-$HOME/.local/share}/stems/update"
pause=${4:-}
source="$folder/source"
log="$folder/update.log"
export GIT_TERMINAL_PROMPT=0

mkdir -p "$folder" || exit 1
exec 9> "$folder/lock"
if ! flock -n 9; then
  echo "Another update of Stems is running already." >&2
  exit 1
fi

# The app waits for this file, and for the lock to be let go.
rm -f "$folder/result"
finish() {
  code=$?
  if [ "$code" = 0 ]; then echo ok; else echo failed; fi > "$folder/result"
  if [ -n "$pause" ]; then
    flock -u 9
    read -rp "Press Enter to close this window. " _ || true
  fi
}
trap finish EXIT
trap 'exit 130' INT TERM HUP

stop() {
  echo
  echo "Stems was not updated: $1"
  exit 1
}

update() {
  for program in git makepkg; do
    command -v "$program" > /dev/null || stop "$program isn't installed."
  done
  # A split that's running would lose nothing, but it takes the whole
  # computer, and so does building.
  splitting="${XDG_CACHE_HOME:-$HOME/.cache}/stems/split.lock"
  if [ -e "$splitting" ] && ! flock -n "$splitting" true; then
    stop "a song is being split on this computer. Try again when it's done."
  fi

  echo "Getting Stems from $repository"
  [ -d "$source/.git" ] || git init -q "$source" || stop "there's no room for it in $folder."
  cd "$source" || exit 1
  git fetch -q --force "$repository" '+refs/tags/v*:refs/tags/v*' || stop "$repository can't be reached."
  if [ -z "$tag" ]; then
    tag=$(git tag --list | grep -E '^v[0-9]+\.[0-9]+\.[0-9]+$' | sort -V | tail -n 1)
    [ -n "$tag" ] || stop "there are no releases in $repository."
  fi
  git -c advice.detachedHead=false checkout -q --force --detach "refs/tags/$tag" || stop "there's no release $tag."
  git clean -qfdx
  # Whatever is installed must be able to tell that it's this version, or it
  # would be offered again and again.
  grep -qx "pkgver=${tag#v}" pkgbuild/PKGBUILD || stop "$tag doesn't hold version ${tag#v}."

  echo "Building Stems ${tag#v}"
  cd pkgbuild || exit 1
  # Politely, for a song that may be playing.
  nice -n 10 makepkg -fsi || stop "it could not be built or installed. The version you had still works."
  echo
  echo "Stems ${tag#v} is installed."
}

update 9>&- 2>&1 | tee -i "$log"
