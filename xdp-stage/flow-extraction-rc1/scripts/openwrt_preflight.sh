#!/bin/sh
# Read-only preflight. Safe over remote SSH; does not attach BPF.
set -u
printf '=== Final RC1 target preflight (no modifications) ===\n'
printf 'Kernel: ';uname -r
printf 'Arch: ';uname -m
printf 'bpffs: '
if grep -Eq '[[:space:]]/sys/fs/bpf[[:space:]]+bpf[[:space:]]' /proc/mounts; then
  echo MOUNTED
else echo NOT_MOUNTED;fi
for cmd in bpftool ip tc; do
  if command -v "$cmd" >/dev/null 2>&1; then echo "$cmd: found";else echo "$cmd: missing";fi
done
printf 'Interfaces (informational):\n'
ip -o link show 2>/dev/null || true
printf 'Memory: \n';head -n 5 /proc/meminfo
printf '\nNOTICE: Debian/glibc host binaries are generally NOT executable on OpenWrt/musl.\n'
printf 'Build userspace with target OpenWrt SDK/musl toolchain; BPF object must pass target verifier.\n'
printf 'NOTICE: This preflight is not an attach/load test.\n'
