CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Werror -std=gnu11
CLANG ?= clang
BPF_CFLAGS ?= -O2 -g -target bpfel -D__TARGET_ARCH_arm64
BPF_INC ?= -I/usr/include/aarch64-linux-gnu
INCLUDE = -Iinclude -Iuserspace

.PHONY: all host test bpf clean
all: host
host: build/export_windows build/configure_flow build/flow_gc build/flow_status build/queue_status build/flow_capacity build/flow_gc_live
build:
	mkdir -p build
build/export_windows: userspace/export_windows.c userspace/window_csv.h userspace/window_order.h userspace/delivery_commit.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/queue_status: userspace/queue_status.c userspace/delivery_pressure.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/flow_capacity: userspace/flow_capacity.c userspace/delivery_pressure.h include/flow_state_internal.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/configure_flow: userspace/configure_flow.c include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/flow_gc: userspace/flow_gc.c userspace/flow_gc_policy.h include/flow_state_internal.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/flow_gc_live: userspace/flow_gc_live.c include/flow_gc_live_policy.h include/flow_state_internal.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/flow_status: userspace/flow_status.c userspace/flow_stats_aggregate.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/test_flow_contract: tests/test_flow_contract.c userspace/window_csv.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/test_window_order: tests/test_window_order.c userspace/window_order.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/test_flow_stats: tests/test_flow_stats.c userspace/flow_stats_aggregate.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/test_flow_gc: tests/test_flow_gc.c userspace/flow_gc_policy.h include/flow_state_internal.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/test_flow_gc_live: tests/test_flow_gc_live.c include/flow_gc_live_policy.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/test_delivery_commit: tests/test_delivery_commit.c userspace/delivery_commit.h userspace/delivery_pressure.h userspace/window_order.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
build/test_export_csv_resume: tests/test_export_csv_resume.c userspace/export_windows.c userspace/delivery_commit.h userspace/window_csv.h include/flow_contract.h | build
	$(CC) $(CFLAGS) $(INCLUDE) $< -o $@
test: build/test_flow_contract build/test_window_order build/test_flow_stats build/test_flow_gc build/test_flow_gc_live build/test_delivery_commit build/test_export_csv_resume
	$(CC) -fsyntax-only -Wall -Wextra -Werror -Wno-unknown-pragmas -Itests/stubs -Iinclude src/xdp_flow_window_kern.c
	./build/test_flow_contract build/test_output.csv
	./build/test_window_order
	./build/test_flow_stats
	./build/test_flow_gc
	./build/test_flow_gc_live
	./build/test_delivery_commit
	./build/test_export_csv_resume
	python3 tests/check_csv.py build/test_output.csv
	python3 tests/check_bpf_pointer_bounds.py
	python3 tests/test_finalize_csv.py
	python3 tests/test_final_cli.py
bpf: | build
	$(CLANG) $(BPF_CFLAGS) $(BPF_INC) -Iinclude -c src/xdp_flow_window_kern.c -o build/xdp_flow_window_kern.o
clean:
	rm -rf build/
