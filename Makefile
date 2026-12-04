# Coil compiler build (C17). Builds under WSL/Linux for now:
#   wsl make            release build -> bin/coil
#   wsl make DEBUG=1    debug build with ASan/UBSan
#   wsl make test       run the test suite
#   wsl make clean

CC      := gcc
CFLAGS  := -std=c17 -Wall -Wextra -Wpedantic -Werror -Icompiler/include -MMD -MP
LDFLAGS :=

ifeq ($(DEBUG),1)
  MODE    := debug
  CFLAGS  += -g -O0 -fno-omit-frame-pointer -fsanitize=address,undefined
  LDFLAGS += -fsanitize=address,undefined
else
  MODE    := release
  CFLAGS  += -O2
endif

SRC_DIR := compiler/src
OBJ_DIR := build/$(MODE)
BIN     := bin/coil
STAMP   := build/.mode-$(MODE)

SRCS := $(wildcard $(SRC_DIR)/*.c)
OBJS := $(SRCS:$(SRC_DIR)/%.c=$(OBJ_DIR)/%.o)

.PHONY: all test clean

all: $(BIN)

# The stamp is recreated when switching DEBUG modes, forcing a relink.
$(BIN): $(OBJS) $(STAMP)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) $(OBJS) -o $@

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(STAMP):
	@mkdir -p $(dir $@)
	@rm -f build/.mode-*
	@touch $@

test: $(BIN)
	@bash tests/run.sh

clean:
	rm -rf build $(BIN)

-include $(OBJS:.o=.d)
