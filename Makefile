# udp forwarder, statically linked (musl + static libsodium)
ifeq ($(origin CC),default)
CC := musl-gcc
endif
SODIUM_DIR := third_party/libsodium-musl
CFLAGS ?= -O2 -g -std=c11 -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes
CFLAGS += -D_GNU_SOURCE -D_FORTIFY_SOURCE=2 -I$(SODIUM_DIR)/include
LDFLAGS += -static -L$(SODIUM_DIR)/lib
LDLIBS += -lsodium -pthread

SRCS := src/rawip.c src/main.c src/common.c src/ini.c src/proto.c src/server.c src/client.c \
        src/dedup.c src/dupsend.c
OBJS := $(SRCS:.c=.o)
BIN := udp-over-rawip

all: $(BIN)

$(BIN): $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

$(OBJS): | $(SODIUM_DIR)/lib/libsodium.a

$(SODIUM_DIR)/lib/libsodium.a:
	./third_party/build_libsodium.sh

test: $(BIN) test-dedup
	unshare -Urn sh -ec "ip link set lo up; python3 tests/test_forward.py"

# the dedup window is pure index arithmetic, so it gets its own unit test
test-dedup: tests/test_dedup.c src/dedup.c src/dedup.h
	$(CC) $(CFLAGS) -Isrc -o tests/test_dedup tests/test_dedup.c src/dedup.c
	./tests/test_dedup

clean:
	rm -f $(OBJS) $(BIN) tests/test_dedup

distclean: clean
	rm -rf third_party/libsodium-musl

.PHONY: all test test-dedup clean distclean
