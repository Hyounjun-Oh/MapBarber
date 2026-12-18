#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber
# Opens MapBarber C++ on any Linux PC, whatever is or is not installed there:
#   ./mapbarber.sh [files, a folder of frames, or dataset::sequence]
#
# The first run installs what is missing and builds the program into build/app next to this script; later runs start
# immediately, and after the sources changed it is built again. What is missing comes from the system's own packages
# (asking for the administrator's password). Where that is not possible - no administrator rights, or a system whose
# packages are too old - compilers and Qt are downloaded into build/tools instead, and nothing else is touched.
#
#   MAPBARBER_TOOLS=private ./mapbarber.sh      always use build/tools, never the system's packages
#   MAPBARBER_TOOLS=system  ./mapbarber.sh      never download anything into build/tools
# Deleting the folder build removes everything this script made, system packages aside.
set -euo pipefail

HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
STORE="$HERE/build"
[ -w "$HERE" ] || STORE="${XDG_CACHE_HOME:-$HOME/.cache}/mapbarber-cpp"  # installed for everybody: each user builds for themselves
BUILD="$STORE/app"
TOOLS="$STORE/tools"
PROGRAM="$BUILD/mapbarber"
LOG="$STORE/mapbarber.log"
MODE="${MAPBARBER_TOOLS:-auto}"

MAMBA_VERSION=2.10.0-0
MAMBA_SUM_x86_64=701f39c06f8e6a670a0e186c8479b9e5c0502a2f0cda6cef65d83bdd2875e8bd
MAMBA_SUM_aarch64=3bb56786e21b9b24024f599fe9185b4a59dc3f9f59937a42311ee583adbbb23c
PRIVATE_PACKAGES=(cxx-compiler "cmake>=3.22" make "qt6-main>=6.6" libgl-devel libopengl-devel "eigen=3.4" "nlohmann_json>=3.10" zlib lz4-c zstd laszip)

say() { echo "mapbarber: $*" >&2; }
stop() { say "$@"; exit 1; }
have() { command -v "$1" >/dev/null 2>&1; }

# ---- is there anything to do?

due() {
  [ -x "$PROGRAM" ] || return 0
  [ "$(cat "$BUILD/.place" 2>/dev/null)" = "$HERE" ] || return 0  # the folder was moved or copied
  [ -z "$(find "$HERE/src" "$HERE/share" "$HERE/third_party" "$HERE/CMakeLists.txt" -newer "$PROGRAM" -print -quit)" ] || return 0
  if have ldd && ldd "$PROGRAM" 2>/dev/null | grep -q "not found"; then return 0; fi  # a system upgrade took a library away
  return 1
}

# ---- building; $1: system or private

compiler() {  # the newest g++ that knows enough C++20
  local name version best="" newest=0
  for name in "${CXX:-}" g++ g++-20 g++-19 g++-18 g++-17 g++-16 g++-15 g++-14 g++-13 g++-12 g++-11; do
    [ -n "$name" ] && have "$name" || continue
    version="$("$name" -dumpversion 2>/dev/null | cut -d. -f1)"
    case "$version" in ''|*[!0-9]*) continue ;; esac
    if [ "$version" -ge 11 ] && [ "$version" -gt "$newest" ]; then best="$name" newest="$version"; fi
  done
  echo "$best"
}

inside() {  # runs a command with the tools chosen
  if [ "$1" = private ]; then shift; MAMBA_ROOT_PREFIX="$TOOLS/root" "$TOOLS/micromamba" run -p "$TOOLS/env" "$@"; else shift; "$@"; fi
}

configure() {
  local how="$1" extra=()
  if [ "$how" = system ]; then
    have cmake && have make || { echo "cmake or make is missing" >>"$LOG"; return 1; }
    local cxx; cxx="$(compiler)"
    [ -n "$cxx" ] || { echo "no g++ 11 or newer" >>"$LOG"; return 1; }
    extra=(-DCMAKE_CXX_COMPILER="$cxx")
  else
    # Under its full name the compiler leads CMake to the linker and archiver that belong to it.
    extra=(-DCMAKE_PREFIX_PATH="$TOOLS/env" -DCMAKE_CXX_COMPILER="$(ls "$TOOLS"/env/bin/*-conda-linux-gnu-g++)" -DCMAKE_BUILD_RPATH="$TOOLS/env/lib")
  fi
  # Settings of another way, or of another place, do not fit.
  if [ "$(cat "$BUILD/.way" 2>/dev/null)" != "$how" ] || [ "$(cat "$BUILD/.place" 2>/dev/null)" != "$HERE" ]; then rm -rf "${BUILD:?}"; fi
  mkdir -p "$BUILD"
  echo "$how" >"$BUILD/.way"
  echo "$HERE" >"$BUILD/.place"
  local out="$BUILD/configure.log"
  inside "$how" cmake -S "$HERE" -B "$BUILD" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -DMAPBARBER_TESTS=OFF "${extra[@]}" >"$out" 2>&1 || { cat "$out" >>"$LOG"; return 1; }
  cat "$out" >>"$LOG"
  ! grep -q "Qt 6 not found" "$out"
}

build() {
  local how="$1" jobs free
  jobs="$(nproc 2>/dev/null || echo 2)"
  free="$(awk '/MemAvailable/ {print int($2 / 1572864)}' /proc/meminfo 2>/dev/null || echo 2)"  # 1.5 GB for each compiler at work
  [ "$free" -lt "$jobs" ] && jobs="$free"
  [ "$jobs" -lt 1 ] && jobs=1
  say "building (a minute or two) ..."
  if ! inside "$how" cmake --build "$BUILD" --target mapbarber mapbarber-cli mapbarber-mcp --parallel "$jobs" >>"$LOG" 2>&1; then
    grep -E "error:|No space left|Killed|cannot find" "$LOG" | tail -n 10 >&2 || true
    return 1
  fi
  touch "$PROGRAM"  # also when what changed made no difference to it
}

# ---- what is missing, from the system's packages

as_root() { if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi; }
may_be_root() {
  [ "$(id -u)" = 0 ] && return 0
  have sudo || return 1
  sudo -n true 2>/dev/null && return 0
  # A password can be asked for only in a terminal, and only those who may use sudo should be asked.
  [ -t 0 ] && [ -t 2 ] && id -nG | tr ' ' '\n' | grep -qxE "sudo|wheel|admin|root"
}

from_system() {
  may_be_root || { say "no administrator rights here"; return 1; }
  local wanted=() known=() name
  if have apt-get; then
    as_root apt-get update -qq >>"$LOG" 2>&1 || true  # a broken source of some other program is no reason to stop
    apt-cache show qt6-base-dev >/dev/null 2>&1 || { say "this system's packages are too old (no Qt 6)"; return 1; }
    wanted=(g++ cmake make qt6-base-dev libqt6opengl6-dev libgl-dev libopengl-dev libgl1-mesa-dri libeigen3-dev nlohmann-json3-dev zlib1g-dev liblz4-dev libzstd-dev libjpeg-dev)
    for name in "${wanted[@]}"; do if apt-cache show "$name" >/dev/null 2>&1; then known+=("$name"); fi; done
    say "installing: ${known[*]}"
    as_root env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends "${known[@]}" >>"$LOG" 2>&1
  elif have dnf; then
    dnf -q list qt6-qtbase-devel >/dev/null 2>&1 || { say "this system's packages are too old (no Qt 6)"; return 1; }
    wanted=(gcc-c++ cmake make qt6-qtbase-devel mesa-libGL-devel libglvnd-devel mesa-dri-drivers eigen3-devel json-devel zlib-devel lz4-devel libzstd-devel libjpeg-turbo-devel)
    say "installing: ${wanted[*]}"
    as_root dnf install -y "${wanted[@]}" >>"$LOG" 2>&1
  elif have pacman; then
    wanted=(gcc cmake make qt6-base libglvnd mesa eigen nlohmann-json zlib lz4 zstd libjpeg-turbo)
    say "installing: ${wanted[*]}"
    as_root pacman -S --needed --noconfirm "${wanted[@]}" >>"$LOG" 2>&1
  elif have zypper; then
    wanted=(gcc-c++ cmake make qt6-base-common-devel qt6-widgets-devel qt6-opengl-devel qt6-openglwidgets-devel qt6-concurrent-devel Mesa-libGL-devel libglvnd-devel eigen3-devel nlohmann_json-devel zlib-devel liblz4-devel libzstd-devel libjpeg8-devel)
    say "installing: ${wanted[*]}"
    as_root zypper --non-interactive install --no-recommends "${wanted[@]}" >>"$LOG" 2>&1
  else
    say "this system's way to install packages is not known"
    return 1
  fi || return 1
  optional_packages || true
}

# Good to have, not needed: LASzip, for LAZ files. Without it they are refused with a reason, and all else works.
# Tried once, and only where it can be: without administrator rights (or without a terminal to ask in) nothing is
# noted, so that a later start by someone who has them still gets the offer.
optional_packages() {
  [ ! -e "$STORE/.optional" ] || return 1
  may_be_root || return 1
  : >"$STORE/.optional"
  if have apt-get; then
    apt-cache show liblaszip-dev >/dev/null 2>&1 || return 1
    say "installing, for LAZ files: liblaszip-dev"
    as_root env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends liblaszip-dev >>"$LOG" 2>&1
  elif have dnf; then
    say "installing, for LAZ files: laszip-devel"
    as_root dnf install -y laszip-devel >>"$LOG" 2>&1
  elif have pacman; then
    say "installing, for LAZ files: laszip"
    as_root pacman -S --needed --noconfirm laszip >>"$LOG" 2>&1
  elif have zypper; then
    say "installing, for LAZ files: laszip-devel"
    as_root zypper --non-interactive install --no-recommends laszip-devel >>"$LOG" 2>&1
  else
    return 1
  fi
}

# ---- or into a folder of its own

fetch() {
  if have curl; then curl -fsSL --retry 3 -o "$2" "$1"; elif have wget; then wget -q -O "$2" "$1"
  elif have python3; then python3 -c 'import sys, urllib.request; urllib.request.urlretrieve(sys.argv[1], sys.argv[2])' "$1" "$2"
  else say "curl, wget or python3 is needed to download anything"; return 1; fi || { say "the download failed; is there an internet connection?"; return 1; }
}

private_tools() {
  [ "$(cat "$TOOLS/.ready" 2>/dev/null)" = "$TOOLS ${PRIVATE_PACKAGES[*]}" ] && return 0
  local machine part sum free
  machine="$(uname -m)"
  case "$machine" in
    x86_64) part=linux-64 sum="$MAMBA_SUM_x86_64" ;;
    aarch64) part=linux-aarch64 sum="$MAMBA_SUM_aarch64" ;;
    *) say "there are no ready-made tools for this kind of processor ($machine)"; return 1 ;;
  esac
  mkdir -p "$TOOLS"
  free="$(df -Pk "$TOOLS" 2>/dev/null | awk 'NR == 2 {print int($4 / 1024)}')"  # nothing where it cannot be told
  [ -z "$free" ] || [ "$free" -ge 3000 ] || { say "compilers and Qt need 3000 MB in $TOOLS, but only $free MB are free"; return 1; }
  say "downloading compilers and Qt into $TOOLS (about 2 GB on disk; the system is not changed) ..."
  rm -rf "${TOOLS:?}/env" "${TOOLS:?}/root" "${TOOLS:?}/.ready"
  fetch "https://github.com/mamba-org/micromamba-releases/releases/download/$MAMBA_VERSION/micromamba-$part" "$TOOLS/micromamba.part" || return 1
  echo "$sum  $TOOLS/micromamba.part" | sha256sum -c --status || { say "what was downloaded is not what it should be; nothing was run"; rm -f "$TOOLS/micromamba.part"; return 1; }
  chmod +x "$TOOLS/micromamba.part"
  mv "$TOOLS/micromamba.part" "$TOOLS/micromamba"
  if ! MAMBA_ROOT_PREFIX="$TOOLS/root" "$TOOLS/micromamba" create -y -q -p "$TOOLS/env" --no-rc --override-channels -c conda-forge "${PRIVATE_PACKAGES[@]}" >>"$LOG" 2>&1; then
    say "compilers and Qt could not be installed; is there an internet connection?"
    return 1
  fi
  rm -rf "${TOOLS:?}/root/pkgs"  # the packages as they were downloaded
  echo "$TOOLS ${PRIVATE_PACKAGES[*]}" >"$TOOLS/.ready"
}

# ---- all of it

make_ready() {
  [ "$(uname -s)" = Linux ] || stop "this program runs on Linux (on Windows: in WSL 2)"
  mkdir -p "$STORE" 2>/dev/null && [ -w "$STORE" ] || stop "nothing can be written to $STORE, and that is where the program is to be built"
  : >"$LOG"
  if [ -x "$PROGRAM" ]; then say "something changed, making it ready again ..."; else say "first run ..."; fi
  if [ "$MODE" != private ]; then
    if configure system || { from_system && configure system; }; then
      # Everything needed was there already, but not what reads LAZ files: that is asked for once.
      if grep -q "LASzip not found$\|LASzip not found," "$BUILD/configure.log" 2>/dev/null && optional_packages; then configure system || true; fi
      build system && return 0
      [ "$MODE" = system ] || say "that did not work with what this system has"
    fi
    [ "$MODE" != system ] || stop "not possible with this system's packages; everything that was said is in $LOG"
  fi
  if private_tools && configure private && build private; then return 0; fi
  stop "it could not be made ready; everything that was said is in $LOG"
}

if due; then
  make_ready
elif [ ! -e "$STORE/.optional" ] && [ "$(cat "$BUILD/.way" 2>/dev/null)" = system ] && grep -q "LASzip not found" "$BUILD/configure.log" 2>/dev/null; then
  # Built already, but without what reads LAZ files: offered once, to whoever can install it.
  : >>"$LOG"
  if optional_packages; then configure system && build system || true; fi
fi

# With Wayland, Qt's plugin for it may be missing; X11 programs always run there.
if [ -n "${WAYLAND_DISPLAY:-}" ] && [ -n "${DISPLAY:-}" ] && [ -z "${QT_QPA_PLATFORM:-}" ]; then export QT_QPA_PLATFORM=xcb; fi
if [ "$(cat "$BUILD/.way" 2>/dev/null)" = private ]; then unset QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH; fi  # of some other Qt
exec "$PROGRAM" "$@"
