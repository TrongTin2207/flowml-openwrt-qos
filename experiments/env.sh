# source me (bash). Access to the board (vnpt-2) and to pi42 for the hybrid_ml experiments.
#   bssh CMD             run on the board          pssh CMD             run on pi42
#   bput FILE... DIR     copy to the board         pput FILE... DIR     copy to pi42
#   bget REMOTE LOCAL    copy from the board       pget REMOTE LOCAL    copy from pi42
HML=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
BOARD=${BOARD:-192.168.101.233}          # WAN-side address of the board (eth0.1)
PI=${PI:-user@<PI_TAILSCALE_IP>}            # pi42 over tailscale; its LAN address is 192.168.1.50
SRV=${SRV:-192.168.101.218}              # this server, on the WAN side of the board
PY=${PY:-/home/user/miniconda3/envs/vnpt/bin/python}
BDIR=/tmp/hml                            # work dir on the board (tmpfs)
PDIR=/dev/shm/hml                        # work dir on pi42
_O="-o StrictHostKeyChecking=accept-new -o LogLevel=ERROR -o ConnectTimeout=10 -o NumberOfPasswordPrompts=1 -o ServerAliveInterval=15"
_b(){ SSH_ASKPASS=$HML/env/ask_board.sh SSH_ASKPASS_REQUIRE=force setsid -w ssh $_O root@$BOARD "$@"; }
_p(){ SSH_ASKPASS=$HML/env/ask_pi.sh SSH_ASKPASS_REQUIRE=force setsid -w ssh $_O $PI "$@"; }
bssh(){ _b "$@" </dev/null; }
pssh(){ _p "$@" </dev/null; }
bput(){ local n=$#; local d=${!n} f; for f in "${@:1:$((n-1))}"; do _b "cat > $d/$(basename $f)" < "$f" || return 1; done; }
pput(){ local n=$#; local d=${!n} f; for f in "${@:1:$((n-1))}"; do _p "cat > $d/$(basename $f)" < "$f" || return 1; done; }
bget(){ bssh "cat $1" > "$2"; }
pget(){ pssh "cat $1" > "$2"; }
