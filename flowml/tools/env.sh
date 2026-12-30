# source me. Board / LANforge access for flowml-kmod (lab: ../base/lab).
#   bssh CMD            run on vnpt-3 (through the jump host)
#   bput FILE... DIR    copy files to vnpt-3
#   bget REMOTE LOCAL   copy a file from vnpt-3
#   lssh CMD            run on LANforge
ENV13=/home/user/vnpt/experiments/base/lab/env
export SSH_ASKPASS=$ENV13/ap.sh SSH_ASKPASS_REQUIRE=force DISPLAY=:0
O="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=30"
JH=user@<JUMP_HOST>; LF=user@<LANFORGE_HOST>; BOARD=${BOARD:-10.42.0.13}
PX="ProxyCommand=ssh $O -W %h:%p $JH"; [ -n "$DIRECT" ] && PX="ProxyCommand=none"   # DIRECT=1: board on local net
bssh(){ setsid -w ssh $O -o "$PX" root@$BOARD "$@" </dev/null 2>&1 | grep -v X11; return ${PIPESTATUS[0]}; }
bput(){ local n=$#; local dst=${!n}; setsid -w scp -O -q $O -o "$PX" "${@:1:$((n-1))}" root@$BOARD:$dst </dev/null; }
bget(){ setsid -w scp -O -q $O -o "$PX" root@$BOARD:$1 $2 </dev/null; }
lssh(){ setsid -w ssh $O $LF "$@" </dev/null; }
lput(){ local n=$#; local dst=${!n}; setsid -w scp -q $O "${@:1:$((n-1))}" $LF:$dst </dev/null; }
