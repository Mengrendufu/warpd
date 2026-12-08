#!/usr/bin/env bash
#
# build.sh - configure and build warpd with CMake + Ninja, driven from WSL.
#
# Layout this script assumes:
#   application/           application layer (main, sst_config, app modules)
#   bsp/                   board support: SST_Kernel_* hooks and the tick source
#   ports/                 port-side headers owned by this project
#   3rd_party/sm_sst       SST core + win32 port (upstream, unmodified)
#   3rd_party/sm_hsm       hierarchical state machine (upstream, unmodified)
#
# The toolchain is a Windows binary, so the sources have to sit on a path the
# Windows side can see: the tree is mirrored into %TEMP% and CMake is driven
# through cmd.exe. (Invoking a .exe straight from WSL breaks gcc's prefix
# detection: it fails with "cannot execute 'cc1'" because argv[0] arrives as
# a Linux path.)
#
# Source and build trees are kept apart so that re-mirroring the sources does
# not throw away the CMake/Ninja build tree:
#
#   %TEMP%\warpd_build\src\    mirrored sources (cleared and re-extracted, mtimes kept)
#   %TEMP%\warpd_build\out\    CMake build tree (incremental)

set -euo pipefail

# Windows paths are written with forward slashes on purpose: cmd.exe accepts
# them and it keeps this script free of backslash-escaping.
MINGW_BIN_WIN="${MINGW_BIN_WIN:-C:/mengrendufu/software_ins/mingw/mingw64/bin}"
CMAKE_BIN_WIN="${CMAKE_BIN_WIN:-C:/msys64/ucrt64/bin/cmake.exe}"
NINJA_BIN_WIN="${NINJA_BIN_WIN:-C:/msys64/ucrt64/bin/ninja.exe}"
CMD_EXE="${CMD_EXE:-/mnt/c/Windows/System32/cmd.exe}"

GCC_WIN="${MINGW_BIN_WIN}/x86_64-w64-mingw32-gcc.exe"

REPO_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)

[ -x "$CMD_EXE" ] || { echo "build.sh: $CMD_EXE not found (WSL interop disabled?)" >&2; exit 1; }
[ -d /mnt/c ] || { echo "build.sh: /mnt/c is not mounted" >&2; exit 1; }

# Ask Windows for %TEMP%. The cwd must not be a \\wsl.localhost UNC path,
# otherwise cmd.exe falls back to C:\Windows and prints a warning.
TEMP_WIN=$(cd /mnt/c && "$CMD_EXE" /c "echo %TEMP%" | tr -d '\r' | tail -n 1)

# Refuse to continue unless %TEMP% really resolved to a Windows drive. An empty
# answer would turn the build root into a relative path inside the repository,
# and "wslpath -u ''" happily prints "." instead of failing.
case "$TEMP_WIN" in
	[A-Za-z]:\\*) ;;
	*) echo "build.sh: could not resolve %TEMP% (got '$TEMP_WIN')" >&2; exit 1 ;;
esac

TEMP_WSL=$(wslpath -u "$TEMP_WIN")
case "$TEMP_WSL" in
	/mnt/*) ;;
	*) echo "build.sh: %TEMP% is not on a mounted Windows drive: '$TEMP_WSL'" >&2; exit 1 ;;
esac

ROOT_WSL="$TEMP_WSL/warpd_build"
SRC_WSL="$ROOT_WSL/src"
OUT_WSL="$ROOT_WSL/out"

# Guard the paths we are about to write into: never touch anything that is not
# a directory we own, and never `rm -rf`.
for p in "$ROOT_WSL" "$SRC_WSL" "$OUT_WSL"; do
	if [ -e "$p" ] && [ ! -d "$p" ]; then
		echo "build.sh: $p exists but is not a directory" >&2
		exit 1
	fi
done
mkdir -p "$SRC_WSL"

echo "build.sh: mirroring sources to $TEMP_WIN\\warpd_build\\src"
# Clear the mirror first: overwriting in place leaves behind sources that were
# renamed or deleted in the repo. tar restores mtimes, so unchanged files keep
# their timestamps and Ninja still builds incrementally.
find "$SRC_WSL" -mindepth 1 -delete
(cd "$REPO_DIR" && tar -cf - --exclude=.git --exclude='*.o' .) | (cd "$SRC_WSL" && tar -xf -)

# %TEMP% is expanded by cmd itself on purpose: passing a literal "C:\\..."
# argument through WSL interop mangles it (cmd reports
# "The filename, directory name, or volume label syntax is incorrect.").
# Starting from /mnt/c also keeps cmd.exe from warning about a UNC cwd.
echo "build.sh: configuring (Ninja) and building"
CMAKE_OPTS="-S . -B ../out -G Ninja -DCMAKE_BUILD_TYPE=Debug"
CMAKE_OPTS="$CMAKE_OPTS -DCMAKE_C_COMPILER=$GCC_WIN -DCMAKE_MAKE_PROGRAM=$NINJA_BIN_WIN"
(cd /mnt/c && "$CMD_EXE" /c "cd /d %TEMP%\\warpd_build\\src && \
	$CMAKE_BIN_WIN $CMAKE_OPTS && $CMAKE_BIN_WIN --build ../out")

if [ -f "$OUT_WSL/warpd.exe" ]; then
	echo "build.sh: built $(wslpath -w "$OUT_WSL/warpd.exe")"
else
	echo "build.sh: warpd.exe was not produced (expected $OUT_WSL/warpd.exe)" >&2
	exit 1
fi
