# GhostScan QNX - host build for the portable core.
#
# This Makefile builds and tests the parts of the project that are
# portable C (definitions layer, vehicle-state model, simulator,
# interface contracts, owner-device rotation auth core).
# The QNX SDP build for the target services is separate - see
# README.md.

CC      ?= gcc
CFLAGS  ?= -std=c99 -Wall -Wextra -Werror -pedantic -Iinclude
BUILD   := build

CORE_SRC := src/dtc_defs.c
SIM_SRC  := src/vehicle_state.c src/safety.c sim/sim_engine.c
CONTRACT_SRC := src/vehicle_state.c src/gauge_themes.c \
		src/bus_contract.c src/pps_format.c src/voice_intents.c
AUTH_SRC := src/rotation.c src/epoch_store.c
SAFETY_SRC := src/vehicle_state.c src/safety.c sim/sim_engine.c
TEST_BIN := $(BUILD)/test_dtc_defs
SIM_BIN  := $(BUILD)/test_sim
CONTRACT_BIN := $(BUILD)/test_contracts
AUTH_BIN := $(BUILD)/test_auth
SAFETY_BIN := $(BUILD)/test_safety

.PHONY: all test clean

all: test

$(BUILD):
	mkdir -p $(BUILD)

$(TEST_BIN): $(CORE_SRC) tests/test_dtc_defs.c include/dtc_defs.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(CORE_SRC) tests/test_dtc_defs.c

$(SIM_BIN): $(CORE_SRC) $(SIM_SRC) tests/test_sim.c \
		include/dtc_defs.h include/vehicle_state.h sim/sim_engine.h | $(BUILD)
	$(CC) $(CFLAGS) -Isim -o $@ $(CORE_SRC) $(SIM_SRC) tests/test_sim.c -lm

$(CONTRACT_BIN): $(CORE_SRC) $(CONTRACT_SRC) tests/test_contracts.c \
		include/dtc_defs.h include/vehicle_state.h include/gauge_themes.h \
		include/bus_contract.h include/msg_proto.h include/pps_layout.h \
		include/voice_intents.h \
		| $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(CORE_SRC) $(CONTRACT_SRC) tests/test_contracts.c -lm

$(AUTH_BIN): $(AUTH_SRC) tests/test_auth.c \
		include/rotation.h include/epoch_store.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(AUTH_SRC) tests/test_auth.c -lcrypto

$(SAFETY_BIN): $(CORE_SRC) $(SAFETY_SRC) tests/test_safety.c \
		include/dtc_defs.h include/vehicle_state.h include/safety.h \
		sim/sim_engine.h | $(BUILD)
	$(CC) $(CFLAGS) -Isim -o $@ $(CORE_SRC) $(SAFETY_SRC) \
		tests/test_safety.c -lm

test: $(TEST_BIN) $(SIM_BIN) $(CONTRACT_BIN) $(AUTH_BIN) $(SAFETY_BIN)
	./$(TEST_BIN)
	./$(SIM_BIN)
	./$(CONTRACT_BIN)
	./$(AUTH_BIN)
	./$(SAFETY_BIN)

clean:
	rm -rf $(BUILD)
