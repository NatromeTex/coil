# Coil compiler build (C17). Builds under WSL/Linux for now:
#   wsl make            release build -> bin/coil
#   wsl make LLVM=1     the same with Clang and LLD built in (needs `make llvm`)
#   wsl make DEBUG=1    debug build with ASan/UBSan
#   wsl make test       run the test suite
#   wsl make clean
#   wsl make llvm       build the vendored LLVM (run vendor/setup.sh first)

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

# LLVM=1 links Clang and LLD into coil, so `coil build` needs no C++ compiler.
# Without it coil is quick to build and uses g++.
ifeq ($(LLVM),1)
  ifeq ($(DEBUG),1)
    $(error LLVM=1 and DEBUG=1 can't be combined: the LLVM libraries are built without sanitizers)
  endif
  LLVM_DIR := $(or $(COIL_LLVM_DIR),$(or $(XDG_CACHE_HOME),$(HOME)/.cache)/coil/llvm)/install
  LLVM_KEY := $(LLVM_DIR)/.coil-key
  ifeq ($(wildcard $(LLVM_KEY)),)
    ifeq ($(filter llvm clean,$(MAKECMDGOALS)),)
      $(error LLVM is not built in $(LLVM_DIR); run vendor/setup.sh, then make llvm)
    endif
  endif
  MODE     := release-llvm
  CFLAGS   += -DCOIL_BUNDLED_LLVM
  CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Werror -fno-rtti -fno-exceptions -Icompiler/include \
              -isystem $(LLVM_DIR)/include -DCOIL_BUNDLED_LLVM -MMD -MP
  LLVM_CXX := $(LLVM_DIR)/bin/clang++
  LDFLAGS  += -fuse-ld=lld -static-libstdc++ -static-libgcc -Wl,--gc-sections -Wl,--icf=safe -s
  LDLIBS   := -L$(LLVM_DIR)/lib -Wl,--start-group \
              $(patsubst $(LLVM_DIR)/lib/lib%.a,-l%,$(wildcard $(LLVM_DIR)/lib/*.a)) \
              -Wl,--end-group -lpthread -ldl -lm
  LINK     := $(LLVM_CXX)
  CLANG_HEADERS := lib/clang/.coil-key
else
  LINK     := $(CC)
endif

SRC_DIR := compiler/src
OBJ_DIR := build/$(MODE)
BIN     := bin/coil
STAMP   := build/.mode-$(MODE)

SRCS := $(wildcard $(SRC_DIR)/*.c)
OBJS := $(SRCS:$(SRC_DIR)/%.c=$(OBJ_DIR)/%.o)
ifeq ($(LLVM),1)
  OBJS += $(OBJ_DIR)/toolchain.o
endif

.PHONY: all test clean llvm

all: $(BIN)

# The stamp is recreated when switching modes, forcing a relink.
$(BIN): $(OBJS) $(STAMP) $(LLVM_KEY) $(CLANG_HEADERS)
	@mkdir -p $(dir $@)
	$(LINK) $(LDFLAGS) $(OBJS) $(LDLIBS) -o $@

# Clang's own headers (stddef.h, intrinsics), which coil expects beside bin/.
lib/clang/.coil-key: $(LLVM_KEY)
	@rm -rf lib/clang
	@mkdir -p lib/clang
	cp -R $(LLVM_DIR)/lib/clang/*/include lib/clang/include
	@cp $(LLVM_KEY) $@

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(LLVM_CXX) $(CXXFLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(STAMP):
	@mkdir -p $(dir $@)
	@rm -f build/.mode-*
	@touch $@

test: $(BIN)
	@bash tests/run.sh

# Built outside the repository: see vendor/build-llvm.sh.
llvm:
	@bash vendor/build-llvm.sh

clean:
	rm -rf build lib/clang $(BIN)

-include $(OBJS:.o=.d)
