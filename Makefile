CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Werror -std=c99
LDLIBS ?= -lm -lrt
all: toon-ecoflow
toon-ecoflow: toon-ecoflow.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)
test: toon-ecoflow
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o tests/test_counter tests/test_counter.c $(LDLIBS)
	./tests/test_counter
	python3 tests/test_modbus.py
clean:
	rm -f toon-ecoflow tests/test_counter
.PHONY: all test clean
