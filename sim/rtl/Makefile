# Build and host selftest for the RTL co-simulation bridge. Any C11 compiler, no other tool.
#   make selftest     build and run the selftest on the fake core
#   make bridge.so    build the plugin that NVC loads on the cluster
#   make predictions  print PREDICTIONS.md to stdout
#   make EXP=ssp ...  or EXP=modewait or EXP=drvbt: switch on one experiment (compile time flag)
# The same relative layout holds on the cluster copy (sim/rtl next to src and tests/host).
SRC     := ../../src
HOST    := ../../tests/host
CFLAGS  := -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wshadow \
           -DEOK=0 -DCTUCAN_HW_EXTERN_IO -I$(HOST)/shim -I$(SRC) -I$(HOST) -I.
# Experiments, off by default (see README.md): make EXP=ssp, EXP=modewait or EXP=drvbt. Empty: the plain harness.
EXP     ?=
ifeq ($(EXP),ssp)
CFLAGS  += -DQNX_EXP_SSP
else ifeq ($(EXP),modewait)
CFLAGS  += -DQNX_EXP_MODEWAIT
else ifeq ($(EXP),drvbt)
CFLAGS  += -DQNX_EXP_DRVBT
else ifneq ($(EXP),)
$(error EXP must be empty, ssp, modewait or drvbt, not $(EXP))
endif
BUILD   := build

all: selftest

$(BUILD):
	mkdir -p $@

$(BUILD)/fake_core.o: $(HOST)/fake_core.c $(HOST)/fake_core.h | $(BUILD)
	$(CC) $(CFLAGS) -Dctucan_rd=fake_core_rd -Dctucan_wr=fake_core_wr -c -o $@ $<

$(BUILD)/selftest: selftest.c bridge.c bridge.h checks.def $(SRC)/ctucanfd_hw.c $(BUILD)/fake_core.o | $(BUILD)
	$(CC) $(CFLAGS) -pthread -o $@ selftest.c bridge.c $(SRC)/ctucanfd_hw.c $(BUILD)/fake_core.o

selftest: $(BUILD)/selftest
	./$(BUILD)/selftest

predictions: $(BUILD)/selftest
	./$(BUILD)/selftest -p

bridge.so: bridge.c bridge.h checks.def $(SRC)/ctucanfd_hw.c
	$(CC) $(CFLAGS) -fPIC -shared -o $@ bridge.c $(SRC)/ctucanfd_hw.c -lpthread

clean:
	rm -rf $(BUILD) bridge.so

.PHONY: all selftest predictions clean
