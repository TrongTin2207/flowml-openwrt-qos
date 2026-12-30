#!/bin/sh
# Explicit isolated loader: creates new pins only, NEVER attaches an interface.
set -eu
if [ "$#" -ne 2 ]; then
  echo "Usage: sudo sh scripts/load_pins.sh build/xdp_flow_window_kern.o /sys/fs/bpf/flow_final_run_unique" >&2
  exit 2
fi
obj=$1
root=$2
if [ "$(id -u)" -ne 0 ]; then echo 'Run as root' >&2;exit 1;fi
case "$root" in
  /sys/fs/bpf/flow_final_*) ;;
  *) echo 'Refusing unsafe pin root (must be /sys/fs/bpf/flow_final_...)' >&2;exit 2;;
esac
suffix=${root#/sys/fs/bpf/flow_final_}
case "$suffix" in
  ''|*[!a-zA-Z0-9_-]*) echo 'Pin name must contain only a-z A-Z 0-9 _ -' >&2; exit 2;;
esac
if [ ! -f "$obj" ];then echo "BPF object missing: $obj" >&2;exit 1;fi
if [ -e "$root" ]; then echo "Pin directory already exists: $root" >&2;exit 1;fi
mkdir -m 0700 "$root"
mkdir -m 0700 "$root/maps"
if ! bpftool -d prog load "$obj" "$root/prog" type xdp pinmaps "$root/maps" 2>"/tmp/flow_final_load_$$.log"; then
  cat "/tmp/flow_final_load_$$.log" >&2
  find "$root/maps" -mindepth 1 -maxdepth 1 -type f -delete
  rmdir "$root/maps"
  rmdir "$root"
  exit 1
fi
rm -f "/tmp/flow_final_load_$$.log"
echo "PASS loaded but NOT attached: $root/prog"
echo "MAPS=$root/maps"
echo 'Attach only to a verified capture interface AFTER preflight and safety review.'
