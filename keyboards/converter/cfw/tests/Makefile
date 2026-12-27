# CFW — Host Simulation & Verification Test Suite (no hardware required)

CC     ?= gcc
CFLAGS ?= -Wall -Wextra -Werror -O2
INC     = -I../include -I. -I../wire -I../converters

TESTS   = test_ibmpc_sim test_audit_verify

.PHONY: test clean

test: $(TESTS)
	@set -e; for t in $(TESTS); do echo "=== $$t ==="; ./$$t; done
	@echo "ALL CFW HOST TESTS PASSED."

test_ibmpc_sim: test_ibmpc_sim.c ../cfw_matrix.c ../converters/ibmpc.c
	$(CC) $(CFLAGS) $(INC) -o $@ $^

test_audit_verify: test_audit_verify.c ../cfw_matrix.c ../wire/clock_data_default.c ../converters/ibmpc.c ../converters/adb.c ../converters/ibm5291.c
	$(CC) $(CFLAGS) $(INC) -o $@ $^

clean:
	rm -f $(TESTS)
