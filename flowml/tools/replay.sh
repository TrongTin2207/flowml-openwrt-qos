#!/bin/bash
# replay.sh PCAP_ON_LANFORGE CLIENT_IP TAG [tcpreplay args]: replay a device pcap through vnpt-3 (LAN -> NAT -> WAN)
. "$(dirname "$0")/env.sh"
P=$1; C=$2; T=$3; shift 3
lssh "cd ~/labreplay && echo 1 | sudo -S -p '' bash ./replay_nat_vnpt3_fixed.sh vnpt-3 $P $C \$HOME/labreplay/run_$T $* >/dev/null 2>&1; echo 1 | sudo -S -p '' chown -R lanforge: run_$T; grep -E 'Actual|Rated' run_$T/tcpreplay.log"
