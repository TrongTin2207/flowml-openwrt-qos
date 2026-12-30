#!/bin/sh
# Nap 3 chuong trinh QoS (chua gan). Chuong trinh dau tao va ghim policy_map + qos_stats,
# hai chuong trinh sau dung lai dung hai map do.
set -eu
if [ "$#" -ne 2 ]; then echo "Usage: sh qos_load.sh /sys/fs/bpf/qos_<ten> <thu muc chua qos_*.o>" >&2; exit 2; fi
root=$1
dir=$2
[ "$(id -u)" -eq 0 ] || { echo 'Run as root' >&2; exit 1; }
case "$root" in /sys/fs/bpf/qos_*) ;; *) echo 'Pin root phai la /sys/fs/bpf/qos_...' >&2; exit 2;; esac
[ ! -e "$root" ] || { echo "Da ton tai: $root" >&2; exit 1; }
for f in qos_lan_egress qos_lan_ingress qos_wan_egress; do [ -f "$dir/$f.o" ] || { echo "Thieu $dir/$f.o" >&2; exit 1; }; done
mkdir -p "$root"
log=/tmp/qos_load_$$.log
load() { # $1 ten, con lai: tham so map
  name=$1; shift
  for t in classifier tc; do
    if bpftool prog load "$dir/$name.o" "$root/prog_${name#qos_}" type "$t" "$@" 2>"$log"; then
      echo "PASS loaded $name (type $t): $root/prog_${name#qos_}"; return 0
    fi
    grep -qi 'type' "$log" || break
  done
  echo "LOAD FAIL $name:" >&2; tail -n 60 "$log" >&2; rm -f "$log"; exit 1
}
load qos_lan_egress pinmaps "$root/maps"
load qos_lan_ingress map name policy_map pinned "$root/maps/policy_map" map name qos_stats pinned "$root/maps/qos_stats" map name qos_wan_ports pinned "$root/maps/qos_wan_ports"
load qos_wan_egress map name policy_map pinned "$root/maps/policy_map" map name qos_stats pinned "$root/maps/qos_stats" map name qos_wan_ports pinned "$root/maps/qos_wan_ports"
rm -f "$log"
echo "policy_map cho rf_agent: $root/maps/policy_map"
