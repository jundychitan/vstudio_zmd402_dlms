CC := gcc
CONFIG ?= Debug
PROJECT_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
PROGRAM := $(PROJECT_ROOT)/$(CONFIG)/zmd402_dlms
TEST_OUTPUT := $(PROJECT_ROOT)/tests/build/regression-$(CONFIG)
LIB_NAMES := crc16 dlms hdlc serial transport util meter_read runtime_config output_paths
LIB_SOURCES := $(addprefix $(PROJECT_ROOT)/,$(addsuffix .c,$(LIB_NAMES)))
TEST_OPT := -O0
ifeq ($(CONFIG),Release)
TEST_OPT := -O3
endif

.PHONY: test
test: $(TEST_OUTPUT)
	$(CC) -Wall -Wextra -Werror -fsyntax-only "$(PROJECT_ROOT)/runtime_config.c" "$(PROJECT_ROOT)/output_paths.c"
	ZMD402_DLMS_CONFIG=/nonexistent/zmd402-test.cfg "$(PROGRAM)" -h >/dev/null 2>/dev/null
	"$(TEST_OUTPUT)" "$(PROJECT_ROOT)"

$(TEST_OUTPUT): $(PROJECT_ROOT)/tests/regression.c $(LIB_SOURCES) $(wildcard $(PROJECT_ROOT)/*.h)
	mkdir -p "$(dir $@)"
	$(CC) $(TEST_OPT) -g -Werror -I"$(PROJECT_ROOT)" "$(PROJECT_ROOT)/tests/regression.c" $(LIB_SOURCES) -lm -lconfig -o "$@"
