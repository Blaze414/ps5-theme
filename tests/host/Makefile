# Host (Linux) builds of the plugin for the end-to-end tests.
#   asan:  AddressSanitizer + UBSan, for the functional and robustness tests
#   crash: plain build with a debug crash route, for the crash-handler test

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

# The plugin's sources and page, as the PS5 build has them (sources.mk), on Linux's platform layer.
include sources.mk
SRCS := $(CORE_SRCS) tests/host/platform_linux.c
# installed.c embeds the stop tool built here, as the PS5 build embeds its own.
STOP := build-host/ps5-theme-stop
# Mbed TLS (sources.mk), built once without sanitizers: its own code isn't what the rig tests.
MBEDTLS_LIB  := build-host/libmbedtls.a
MBEDTLS_OBJS := $(patsubst $(MBEDTLS_DIR)/library/%.c,build-host/mbedtls/%.o,$(MBEDTLS_SRCS))
DEPS := $(SRCS) $(CORE_HDRS) $(WEB_EMBED) $(TLS_EMBED) $(STOP) $(MBEDTLS_LIB)
CFLAGS_EMBED := -DSTOP_EMBED='"$(STOP)"' $(MBEDTLS_FLAGS)
LIBS := $(MBEDTLS_LIB) -lpthread -lm

CFLAGS := -std=gnu11 -D_GNU_SOURCE -DTEST_HOOKS -Isrc -g -O1 -fno-omit-frame-pointer \
          -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -Werror

$(MBEDTLS_LIB): $(MBEDTLS_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

build-host/mbedtls/%.o: $(MBEDTLS_DIR)/library/%.c src/tls_config.h
	@mkdir -p $(dir $@)
	$(CC) -O1 -g -Isrc $(MBEDTLS_FLAGS) -I$(MBEDTLS_DIR)/library -c -o $@ $<

all: build-host/ps5-theme-asan build-host/ps5-theme-crash build-host/ps5-theme-stop

build-host/ps5-theme-asan: $(DEPS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(CFLAGS_EMBED) -fsanitize=address,undefined -fno-sanitize-recover=all \
	      -o $@ $(SRCS) $(LIBS)
	python3 tools/seal.py $@

# ThreadSanitizer, for tests/host/run.sh tsan: the same suite, stopping at the first data race between threads.
build-host/ps5-theme-tsan: $(DEPS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(CFLAGS_EMBED) -fsanitize=thread -o $@ $(SRCS) $(LIBS)
	python3 tools/seal.py $@

# Which lines the suite runs (gcov; tests/unit/coverage.py puts it together with the unit tests').
build-host/ps5-theme-cov: $(DEPS)
	mkdir -p build-host
	$(CC) $(filter-out -O1,$(CFLAGS)) -O0 $(CFLAGS_EMBED) -DCOVERAGE --coverage -fprofile-update=atomic -o $@ $(SRCS) $(LIBS)
	python3 tools/seal.py $@

build-host/ps5-theme-crash: $(DEPS)
	mkdir -p build-host
	$(CC) $(CFLAGS) $(CFLAGS_EMBED) -DHOST_TEST -o $@ $(SRCS) $(LIBS)
	python3 tools/seal.py $@

build-host/ps5-theme-stop: tools/stop/stop.c src/running.c tests/host/platform_linux.c $(CORE_HDRS)
	mkdir -p build-host
	$(CC) $(CFLAGS) -fsanitize=address,undefined -fno-sanitize-recover=all \
	      -o $@ tools/stop/stop.c src/running.c tests/host/platform_linux.c -lpthread

.PHONY: all
