# Build everything for vnpt-3 (IPQ5332, kernel 6.6.47, aarch64).
S      ?= $(abspath ../base/toolchain)
KDIR   ?= $(S)/src/kernel
ECM    ?= $(S)/src/ecm
CROSS  ?= $(S)/tc/aarch64--glibc--stable-2024.05-1/bin/aarch64-linux-
KMAKE   = $(MAKE) -C $(KDIR) ARCH=arm64 CROSS_COMPILE=$(CROSS) LOCALVERSION= KBUILD_MODPOST_WARN=1 ECM=$(ECM)

all: kmod user
kmod:
	$(KMAKE) M=$(CURDIR)/kmod/core modules
	$(KMAKE) M=$(CURDIR)/kmod/policy modules
	$(CROSS)strip --strip-debug -o out/flowml_core.ko kmod/core/flowml_core.ko
	$(CROSS)strip --strip-debug -o out/flowml_policy.ko kmod/policy/flowml_policy.ko
user:
	$(MAKE) -C user CROSS=$(CROSS) OUT=$(CURDIR)/out
clean:
	$(KMAKE) M=$(CURDIR)/kmod/core clean
	$(KMAKE) M=$(CURDIR)/kmod/policy clean
	$(MAKE) -C user clean
.PHONY: all kmod user clean
