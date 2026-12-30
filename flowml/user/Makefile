CROSS ?= aarch64-linux-
OUT   ?= ../out
CFLAGS = -O2 -Wall -static
BINS   = flowmlctl flowml-mon flowml-fbd
all: $(addprefix $(OUT)/,$(BINS))
$(OUT)/flowmlctl: flowmlctl.c nl.h ../include/flowml_uapi.h
	$(CROSS)gcc $(CFLAGS) -o $@ $<
$(OUT)/flowml-mon: flowml-mon.c web_page.h web_debug.h nl.h ../include/flowml_uapi.h
	$(CROSS)gcc $(CFLAGS) -o $@ $<
$(OUT)/flowml-fbd: flowml-fbd.c nl.h ../include/flowml_uapi.h ../include/flowml_eval.h
	$(CROSS)gcc $(CFLAGS) -o $@ $<
web_page.h: web/index.html
	(echo 'static const char web_page[] ='; sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' $<; echo ';') > $@
web_debug.h: web/debug.html
	(echo 'static const char web_debug[] ='; sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' $<; echo ';') > $@
clean:
	rm -f web_page.h web_debug.h
