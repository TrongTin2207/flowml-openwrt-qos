#!/bin/bash
# dut_load.sh load|unload|status -- put the build on vnpt-3 and start / stop everything.
#   load:   modules + kernel model, PPE qdisc (tools/qos_setup.sh), flowml-mon (web on :8088,
#           br-lan and ath14 only) and flowml-fbd (userspace fallback)
#   unload: stop the daemons, remove the qdisc, rmmod (ECM accelerates everything again)
# Build first: make kmod && make user. MODEL = kernel model, UMODEL = model of the fallback daemon.
cd "$(dirname "$0")/.." && . tools/env.sh
MODEL=${MODEL:-raw/rf_n32_t10_d20.blob}; UMODEL=${UMODEL:-raw/rf_n32_t10_d20.blob}
case ${1:-load} in
load)
	bssh 'mkdir -p /tmp/flowml'
	bput out/flowml_core.ko out/flowml_policy.ko out/flowmlctl out/flowml-mon out/flowml-fbd \
	     tools/qos_setup.sh tools/cpu.sh $MODEL $UMODEL /tmp/flowml/
	bssh "cd /tmp/flowml && insmod /tmp/flowml/flowml_core.ko && insmod /tmp/flowml/flowml_policy.ko &&
	      ./flowmlctl load $(basename $MODEL) && sh ./qos_setup.sh up;
	      (./flowml-mon --http 8088 --log /tmp/flowml/events.jsonl >/tmp/flowml/mon.log 2>&1 &);
	      (./flowml-fbd --model $(basename $UMODEL) --keep-kernel -v >/tmp/flowml/fbd.log 2>&1 &);
	      sleep 1; cat mon.log fbd.log; ./flowmlctl stats | head -4; dmesg | tail -3" ;;
unload)	# policy first: core cannot go while it is loaded
	bssh 'cd /tmp/flowml; killall flowml-mon flowml-fbd 2>/dev/null; sleep 1; sh ./qos_setup.sh down 2>/dev/null;
	      rmmod flowml_policy; rmmod flowml_core; echo "modules left: $(lsmod | grep -c flowml)";
	      echo "pcc enabled: $(cat /sys/kernel/debug/ecm/ecm_classifier_pcc/enabled)"; dmesg | tail -3' ;;
status)	bssh 'cd /tmp/flowml && ./flowmlctl stats | head -30; pgrep -l flowml' ;;
esac
