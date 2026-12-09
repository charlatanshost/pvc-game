#!/bin/bash
# Build if needed, then start the game, path traced, on the Max 1100.
#
#   ./play.sh                    1280x720 window
#   ./play.sh 960 720            other window size (width height)
#   ./play.sh open [w h]         the open world (assets/open.txt)
#   PVC_MODEL=assets/DamagedHelmet.glb ./play.sh     any option from docs/GUIDE.md
set -e
cd "$(dirname "$0")"
source /opt/intel/oneapi/setvars.sh >/dev/null 2>&1 || true

# rebuild when any source file is newer than the binary
if [ ! -x pvcgame ] || [ -n "$(find . -maxdepth 1 \( -name '*.cpp' -o -name '*.hpp' -o -name build.sh \) -newer pvcgame)" ]; then
  echo "Building (takes about a minute)..."
  ./build.sh
fi

if [ "$1" = "open" ]; then export PVC_SCENE="${PVC_SCENE:-assets/open.txt}"; shift; fi
export PVC_MODE="${PVC_MODE:-pt}"   # path tracing (P switches to the fast raymarch preview)
exec ./pvcgame "$@"
