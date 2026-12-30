#!/bin/sh
# Nap chuong trinh TC chieu xuong (tc_flow_window) va DUNG LAI 7 map da ghim
# boi load_pins.sh (chuong trinh XDP RC1). KHONG gan vao cong nao.
set -eu
if [ "$#" -ne 2 ]; then
  echo "Usage: sh load_tc_pins.sh /sys/fs/bpf/flow_final_<ten> /tmp/flow_rc1/flow_window_tc.o" >&2
  exit 2
fi
root=$1
obj=$2
[ "$(id -u)" -eq 0 ] || { echo 'Run as root' >&2; exit 1; }
case "$root" in
  /sys/fs/bpf/flow_final_*) ;;
  *) echo 'Refusing unsafe pin root (must be /sys/fs/bpf/flow_final_...)' >&2; exit 2;;
esac
[ -f "$obj" ] || { echo "BPF object missing: $obj" >&2; exit 1; }
[ -e "$root/prog" ] || { echo "Chua co $root/prog: chay load_pins.sh (XDP) truoc" >&2; exit 1; }
[ ! -e "$root/prog_tc" ] || { echo "Da ton tai: $root/prog_tc" >&2; exit 1; }
set --
for m in flow_config flow_states flow_windows flow_init_scratch flow_window_scratch flow_stats flow_gc_requests; do
  [ -e "$root/maps/$m" ] || { echo "Thieu map: $root/maps/$m" >&2; exit 1; }
  set -- "$@" map name "$m" pinned "$root/maps/$m"
done
log=/tmp/flow_tc_load_$$.log
for t in classifier tc; do
  if bpftool -d prog load "$obj" "$root/prog_tc" type "$t" "$@" 2>"$log"; then
    rm -f "$log"
    echo "PASS loaded TC (type $t, NOT attached): $root/prog_tc"
    echo "Dung chung map voi XDP: $root/maps"
    exit 0
  fi
  if ! grep -qi 'type' "$log"; then break; fi
done
echo "LOAD FAIL (60 dong cuoi cua log):" >&2
tail -n 60 "$log" >&2
rm -f "$log"
exit 1
