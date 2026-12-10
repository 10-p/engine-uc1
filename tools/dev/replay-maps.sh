#!/usr/bin/env bash
# Replay Unreal Championship's linear-load recordings through the engine, one map at a time (`uc1-bin -linearreplay`,
# BUILD.md "Rebuilding UC1's maps"). For each map, <out dir>/<Map>/ gets the packages the shipped module archive lacks
# (the map and its static mesh packages, as far as the recording reads them) with reads.txt, holes.txt and
# summary.txt: what engine-uc2's tools/cook.py --replay reads.
#
#   tools/dev/replay-maps.sh <disc System dir> <run tree> <out dir> [--umd <dir>] [--dlc <dir>]... [<Map>...]
#
# <disc System dir>  the disc's System folder: common.lin and the maps' .lin (names matched without case).
# --dlc <dir>        a downloadable content folder; its .lin files are found at any depth and replayed after the
#                    disc's common.lin, like the disc's own.
# <run tree>         a game folder whose System/ holds uc1-bin, libopenal.so and the boot inis (Default.ini,
#                    DefUser.ini).
# --umd <dir>        the shipped archive's members (engine-uc2's tools/xumd.py extract of System/XBoxGame.umd), which
#                    every read of a shipped member is checked against (default: the run tree).
# <Map>...           the maps to replay (default: every .lin found but common.lin).
#
# Each replay runs with no window and no sound, nice'd, under a 4 GB memory cap (systemd-run --user, when there is
# one) and a 15-minute limit; one line per map tells how much of the recording the engine read. The replay overwrites
# its outputs: start from an empty <out dir>.
set -uo pipefail

usage() { sed -n 6,7p "$0" >&2; exit 2; }
[ $# -ge 3 ] || usage
disc=$(cd "$1" && pwd) || usage
run=$(cd "$2" && pwd) || usage
mkdir -p "$3"
out=$(cd "$3" && pwd)
shift 3
dlc=()
maps=()
umd=$run
while [ $# -gt 0 ]; do
  case $1 in
    --dlc) dlc+=("$(cd "$2" && pwd)") || usage; shift 2 ;;
    --umd) umd=$(cd "$2" && pwd) || usage; shift 2 ;;
    *) maps+=("$1"); shift ;;
  esac
done

common=$(find "$disc" -maxdepth 1 -iname common.lin | head -1)
[ -n "$common" ] || { echo "replay-maps.sh: no common.lin in $disc" >&2; exit 2; }
[ -x "$run/System/uc1-bin" ] || { echo "replay-maps.sh: no $run/System/uc1-bin" >&2; exit 2; }

# Every recording: the disc's and the downloadable content's.
mapfile -t lins < <( { find "$disc" -maxdepth 1 -iname '*.lin'; for d in ${dlc[@]+"${dlc[@]}"}; do find "$d" -iname '*.lin'; done; } | grep -iv '/common\.lin$' )
if [ ${#maps[@]} -eq 0 ]; then
  for f in "${lins[@]}"; do maps+=("$(basename "$f" | sed 's/\.[lL][iI][nN]$//')"); done
fi

# The texture detail the Xbox loaded with (its XboxClient section): it decides which texture mips load at once.
detail=()
for k in Interface Terrain WeaponSkin PlayerSkin World RenderMap Lightmap; do
  detail+=("-ini:System:[SDL2Drv.SDL2Client]:TextureDetail$k=Lower")
done
detail+=("-ini:System:[SDL2Drv.SDL2Client]:TextureDetailPlayerFace=Normal")

cap=()
if command -v systemd-run >/dev/null 2>&1 && systemd-run --user --scope --quiet true 2>/dev/null; then
  cap=(systemd-run --user --scope --quiet -p MemoryMax=4G -p MemorySwapMax=0 --)
fi

status=0
for map in "${maps[@]}"; do
  lin=$(printf '%s\n' "${lins[@]}" | grep -i "/$map\.lin$" | head -1)
  if [ -z "$lin" ]; then
    echo "$map: no recording"; status=1; continue
  fi
  name=$(basename "$lin" | sed 's/\.[lL][iI][nN]$//')
  mkdir -p "$out/$name"
  ( cd "$run/System" && SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-dummy} ${cap[@]+"${cap[@]}"} timeout -k 30 900 nice -n 10 \
      ./uc1-bin -linearreplay="$name" -linearsrc="$(dirname "$common")" -linearmaplin="\"$lin\"" -linearumd="$umd" \
      -linearout="$out/$name" -nohomedir -windowed -NULLRENDERER -nosound "${detail[@]}" \
      -ini=UCreplay.ini -userini=UserReplay.ini -log="$out/$name/replay.log" > "$out/$name/replay.out" 2>&1 )
  rc=$?
  line=$(grep -h 'consumed\|differs\|ended' "$out/$name/summary.txt" 2>/dev/null | tail -1)
  echo "$name: exit $rc; ${line:-no summary}"
  case $line in *"NOT ALL"*|*differs*|"") status=1 ;; esac
done
exit $status
