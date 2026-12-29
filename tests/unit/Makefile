# The unit tests: one program per tests/unit/test_<module>.c, which includes src/<module>.c itself and is linked with
# the rest of the plugin, on the rig's platform layer.   make -f tests/unit/Makefile check KIND=asan|tsan|cov
include tests/host/Makefile
.DEFAULT_GOAL := check

KIND ?= asan
SAN_asan := -fsanitize=address,undefined -fno-sanitize-recover=all
SAN_tsan := -fsanitize=thread
SAN_cov  := -O0 --coverage -fprofile-update=atomic
UNIT_DIR := build-unit/$(KIND)
UNIT_CFLAGS := $(CFLAGS) $(CFLAGS_EMBED) $(SAN_$(KIND)) -Itests/unit -Wno-unused-function
UNIT_NAMES := $(patsubst tests/unit/test_%.c,%,$(wildcard tests/unit/test_*.c))
UNIT_OBJS := $(patsubst %.c,$(UNIT_DIR)/%.o,$(notdir $(SRCS)))
UNIT_BINS := $(UNIT_NAMES:%=$(UNIT_DIR)/test_%)

$(UNIT_DIR)/main.o: UNIT_CFLAGS += -Dmain=plugin_main
$(UNIT_DIR)/%.o: src/%.c $(DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(UNIT_CFLAGS) -c -o $@ $<
$(UNIT_DIR)/platform_linux.o: tests/host/platform_linux.c $(CORE_HDRS)
	@mkdir -p $(dir $@)
	$(CC) $(UNIT_CFLAGS) -c -o $@ $<
$(UNIT_DIR)/test_%: tests/unit/test_%.c tests/unit/unit.h $(UNIT_OBJS)
	$(CC) $(UNIT_CFLAGS) -o $@ $< $(filter-out $(UNIT_DIR)/$*.o,$(UNIT_OBJS)) $(LIBS)

# One after another: they share the plugin's folder.
check: $(UNIT_BINS)
	@failed=; for t in $(UNIT_NAMES); do echo "== $$t"; timeout 120 $(UNIT_DIR)/test_$$t > $(UNIT_DIR)/$$t.log 2>&1 || failed="$$failed $$t"; \
	  grep -E '^(ok  |FAIL|  tests/|  command|  cannot|[0-9]+ checks)|ERROR: |SUMMARY|runtime error|WARNING: Thread' $(UNIT_DIR)/$$t.log; done; \
	if [ -n "$$failed" ]; then echo "failed:$$failed"; exit 1; fi; echo "all $(words $(UNIT_NAMES)) unit test programs passed"

.PHONY: check
