#!/usr/bin/env bash
# Installs Markdown Viewer (omarchy-mdview) for the current user, built from
# source, so it shows up in the Omarchy app launcher.
#
#   curl -fsSL https://raw.githubusercontent.com/cicorias/omarchy-mdview/main/install.sh | bash
#
# Options, passed after `bash -s --` when piped:
#   --version vX.Y.Z   build that release instead of the latest one
#   --source DIR       build a local checkout instead of downloading a release
#   --prefix DIR       install under DIR instead of ~/.local
#   --uninstall        remove what an earlier run installed
#
# Everything runs from main() on the last line, so a download cut short
# runs nothing at all.

set -euo pipefail

repo="cicorias/omarchy-mdview"
name="omarchy-mdview"
deps=(cmake gcc make qt6-base qt6-declarative qt6-svg qt6-wayland qt6-webengine syntax-highlighting xdg-desktop-portal hicolor-icon-theme)

say() { printf '\033[1m%s\033[0m\n' "$*"; }
fail() { printf 'error: %s\n' "$*" >&2; exit 1; }

refresh_caches() {
  local prefix=$1
  command -v update-desktop-database >/dev/null && update-desktop-database -q "$prefix/share/applications" 2>/dev/null || true
  command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -q -t -f "$prefix/share/icons/hicolor" 2>/dev/null || true
}

uninstall() {
  local prefix=$1 manifest=$2
  [[ -f $manifest ]] || fail "nothing to uninstall: $manifest is missing"
  say "Removing $name from $prefix"
  while IFS= read -r file; do
    [[ -n $file ]] && rm -f -- "$file"
  done <"$manifest"
  rmdir -- "$prefix/share/licenses/$name" 2>/dev/null || true
  rm -rf -- "$(dirname "$manifest")"
  refresh_caches "$prefix"
  say "Removed. Your settings stay in ~/.config/$name."
}

install_deps() {
  if ! command -v pacman >/dev/null; then
    say "Not an Arch system: make sure these are installed: ${deps[*]}"
    return
  fi
  local missing=()
  for dep in "${deps[@]}"; do
    pacman -Qq "$dep" >/dev/null 2>&1 || missing+=("$dep")
  done
  if ((${#missing[@]})); then
    say "Installing what it needs to build: ${missing[*]}"
    sudo pacman -S --needed --noconfirm "${missing[@]}"
  fi
}

latest_version() {
  curl -fsSL "https://api.github.com/repos/$repo/releases/latest" |
    sed -n 's/.*"tag_name": *"\([^"]*\)".*/\1/p' | head -n1
}

main() {
  local version="" source="" prefix="$HOME/.local" remove=false
  while (($#)); do
    case $1 in
      --version) version=${2:?--version needs a tag, like v0.1.0}; shift 2 ;;
      --source) source=${2:?--source needs a folder}; shift 2 ;;
      --prefix) prefix=${2:?--prefix needs a folder}; shift 2 ;;
      --uninstall) remove=true; shift ;;
      -h | --help) sed -n '2,15p' "$0" 2>/dev/null || true; exit 0 ;;
      *) fail "unknown option: $1" ;;
    esac
  done

  local manifest="$prefix/share/$name/install_manifest.txt"
  if $remove; then
    uninstall "$prefix" "$manifest"
    return
  fi

  if command -v pacman >/dev/null && pacman -Qq "$name" >/dev/null 2>&1; then
    fail "$name is already installed as a package; update it with your package manager instead"
  fi

  install_deps

  # Global, not local: the EXIT trap runs after main() has returned.
  work=$(mktemp -d)
  trap 'rm -rf -- "${work:-}"' EXIT

  if [[ -n $source ]]; then
    source=$(cd "$source" && pwd)
    say "Building $name from $source"
  else
    [[ -n $version ]] || version=$(latest_version)
    [[ -n $version ]] || fail "couldn't find a release of $repo"
    say "Downloading $name $version"
    curl -fsSL "https://github.com/$repo/archive/refs/tags/$version.tar.gz" | tar -xz -C "$work"
    source=$(find "$work" -mindepth 1 -maxdepth 1 -type d | head -n1)
  fi
  [[ -f $source/CMakeLists.txt ]] || fail "$source is not an $name checkout"

  say "Building"
  cmake -S "$source" -B "$work/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" >/dev/null
  cmake --build "$work/build" --target "$name" -j"$(nproc)"

  say "Installing into $prefix"
  cmake --install "$work/build" >/dev/null
  mkdir -p "$(dirname "$manifest")"
  cp "$work/build/install_manifest.txt" "$manifest"
  refresh_caches "$prefix"

  say "Done. Open Markdown Viewer from the app launcher (Super + Space), or run: $name ~/some/folder"
  case ":$PATH:" in
    *":$prefix/bin:"*) ;;
    *) say "Note: $prefix/bin is not on your PATH, so the command needs its full path; the launcher works regardless." ;;
  esac
}

main "$@"
