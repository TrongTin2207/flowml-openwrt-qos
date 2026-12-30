#!/bin/bash
# ProxyCommand: a pipe to pi42's LAN address (192.168.50.2:22) through the board, for when tailscale on the pi is down
. "$(dirname "$0")/../env.sh"
SSH_ASKPASS=$HML/env/ask_board.sh SSH_ASKPASS_REQUIRE=force exec setsid -w ssh $_O root@$BOARD "nc 192.168.50.2 22"
