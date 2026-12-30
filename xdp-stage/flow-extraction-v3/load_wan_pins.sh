#!/bin/sh
# Nap XDP chieu xuong (cong WAN, truoc de-NAT) va DUNG LAI 9 map da ghim boi load_pins.sh
# (XDP chieu len v3). KHONG gan vao cong nao.
set -eu
[ "$#" -eq 2 ] || { echo "Usage: sh load_wan_pins.sh /sys/fs/bpf/flow_final_<ten> xdp_flow_window_wan_v3.o" >&2; exit 2; }
root=$1; obj=$2
case "$root" in /sys/fs/bpf/flow_final_*) ;; *) echo "Pin root khong hop le" >&2; exit 2;; esac
[ -f "$obj" ] || { echo "Thieu $obj" >&2; exit 1; }
[ -e "$root/prog" ] || { echo "Chua co $root/prog: nap XDP chieu len v3 truoc" >&2; exit 1; }
[ ! -e "$root/prog_wan" ] || { echo "Da ton tai $root/prog_wan" >&2; exit 1; }
set --
for m in flow_config flow_states flow_windows flow_init_scratch flow_window_scratch flow_stats flow_gc_requests flow_nat_index flow_nat_stats; do
  [ -e "$root/maps/$m" ] || { echo "Thieu map $root/maps/$m (XDP chieu len khong phai v3?)" >&2; exit 1; }
  set -- "$@" map name "$m" pinned "$root/maps/$m"
done
log=/tmp/flow_wan_load_$$.log
if bpftool -d prog load "$obj" "$root/prog_wan" type xdp "$@" 2>"$log"; then
  rm -f "$log"; echo "PASS nap XDP WAN (chua gan): $root/prog_wan"; exit 0
fi
echo "LOAD FAIL (60 dong cuoi):" >&2; tail -n 60 "$log" >&2; rm -f "$log"; exit 1
