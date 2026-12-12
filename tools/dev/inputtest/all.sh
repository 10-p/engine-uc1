#!/usr/bin/env bash
# all.sh <run-tree> <out-dir>: the input test channel's scenarios on the native build, each checked by check.py.
# Needs the run tree's Entry and MenuLevel maps. INPUTTEST_DISPLAY / INPUTTEST_WRAP as for run.sh.
set -u
RUN="${1:?usage: all.sh <run-tree> <out-dir>}"
OUT="${2:?}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ARGS=(-nohomedir -windowed -nosound -resx=1024 -resy=768)
status=0
run() {
    local scen=$1 url=$2
    shift 2
    rm -f "$RUN/System/UC.ini" "$RUN/System/User.ini"
    "$HERE/run.sh" "$RUN" "$HERE/$scen.scen" "$OUT/$scen" "$url" "${ARGS[@]}" "$@" > /dev/null
    echo "== $scen"
    "$HERE/check.py" "$scen" "$OUT/$scen/game.log" || status=1
}
run pads-menu 'MenuLevel?Menu=XInterfaceCommon.MenuPreBeginMain'
run split 'Entry?Game=XGame.xDeathMatch'
run split4 'Entry?Game=XGame.xDeathMatch' -UFRONTLOG -ini:System:[SDL2Drv.SDL2Client]:WindowedViewportX=1280 \
    -ini:System:[SDL2Drv.SDL2Client]:WindowedViewportY=720
run mouse 'Entry?Game=XGame.xDeathMatch'
run rumble 'Entry?Game=XGame.xDeathMatch'
run travel 'MenuLevel?Menu=XInterfaceCommon.MenuPreBeginMain'
exit $status
