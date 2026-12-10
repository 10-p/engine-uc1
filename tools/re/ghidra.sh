#!/bin/sh
# Ghidra's headless analyzer on UC1's Xbox executables and the reference DLLs: one project per binary in
# <work>/analysis/ghidra/proj (named after the file). Ghidra's settings, caches and temporary files stay under
# <work>/tools/ghidra-home; the XBE loader (ghidra-xbe) is installed there.
#   ghidra.sh import <file> [<file>...]          import and analyse binaries
#   ghidra.sh run <program> <script> [args...]   run a script of tools/re/scripts on an analysed program
# One Ghidra run at a time per project: a second one fails on the project's lock.
set -u
repo=$(cd "$(dirname "$0")/../.." && pwd)
work=$(cd "$repo/.." && pwd)
g=${GHIDRA_HOME:-/home/ion/tools/ghidra_12.1.3_PUBLIC}
[ -x "$g/support/analyzeHeadless" ] || { echo "Ghidra not found (set GHIDRA_HOME)"; exit 2; }
h=$work/tools/ghidra-home
mkdir -p "$h/config" "$h/cache" "$h/data" "$h/home" "$h/tmp" "$work/analysis/ghidra/proj"
export XDG_CONFIG_HOME=$h/config XDG_CACHE_HOME=$h/cache XDG_DATA_HOME=$h/data
export _JAVA_OPTIONS="-Djava.io.tmpdir=$h/tmp"
[ -n "${JAVA_HOME:-}" ] || export JAVA_HOME=$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")
cmd=$1; shift
case $cmd in
  import) for f in "$@"; do
            f=$(realpath "$f")
            "$g/support/analyzeHeadless" "$work/analysis/ghidra/proj" "$(basename "$f")" -import "$f" -overwrite \
                -max-cpu "${GHIDRA_CPUS:-8}" || exit 1
          done ;;
  run)    prog=$1; script=$2; shift 2
          exec "$g/support/analyzeHeadless" "$work/analysis/ghidra/proj" "$prog" -process "$prog" -noanalysis \
               -scriptPath "$repo/tools/re/scripts" -postScript "$script" "$@" ;;
  *) sed -n 2,7p "$0"; exit 2 ;;
esac
