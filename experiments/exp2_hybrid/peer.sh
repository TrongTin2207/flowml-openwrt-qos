#!/bin/bash
# peer.sh KIND SECONDS ROOM -- the other participant of the Jitsi call of app.sh (voice | rtvideo), run on the lab server
# by run_inet.sh, so that the pi has only one browser to run. Same page, same speech and film files as the pi.
# Needs in PEER_DIR (default: the scratch directory of the session that made it; it may be gone after a reboot):
# chrome/chrome-headless-shell-linux64/chrome-headless-shell (Chrome for Testing), svenv/ (a Python venv with
# "websockets"), media/speech.wav and media/cam.mjpeg (copied from the pi's /tmp/hml).
D=$(cd "$(dirname "$0")" && pwd); P=${PEER_DIR:-/tmp/claude-1002/s/380719777803/scratchpad}
[ -x $P/chrome/chrome-headless-shell-linux64/chrome-headless-shell ] || { echo "no browser in $P/chrome"; exit 1; }
CHROME=$P/chrome/chrome-headless-shell-linux64/chrome-headless-shell PYV=$P/svenv/bin/python MEDIA_DIR=$P/media PORT=9331 WHO=server ROOM=$3 exec bash $D/app.sh $1 $2
