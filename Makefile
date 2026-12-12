# Coil compiler build. setup.sh (Windows: setup.bat) runs it; by hand:
#   make            coil without Clang, which uses g++: quick to build -> bin/coil
#   make LLVM=1     coil with Clang and LLD built in (needs `make llvm`)
#   make DEBUG=1    debug build with ASan/UBSan
#   make test       run the test suite
#   make clean
#   make llvm       build the vendored LLVM and the target libraries

# On Windows everything is built with llvm-mingw, which setup.bat downloads.
# ("exec" makes make use its shell, so "bash" is Git's and not WSL's.)
OS_NAME := $(shell uname -s)
ifneq ($(filter MINGW% MSYS%,$(OS_NAME)),)
  OS_NAME := Windows
  CC      := clang
  EXE     := .exe
else
  CC      := gcc
endif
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
  # <cache>/install and <cache>/targets/lib: see vendor/common.sh.
  LLVM_CACHE := $(shell exec bash -c '. vendor/common.sh; echo "$$cache"')
  LLVM_DIR := $(LLVM_CACHE)/install
  LLVM_KEY := $(LLVM_DIR)/.coil-key
  LIB_KEY  := $(LLVM_CACHE)/targets/lib/.coil-key
  ifneq ($(words $(wildcard $(LLVM_KEY) $(LIB_KEY))),2)
    ifeq ($(filter llvm clean,$(MAKECMDGOALS)),)
      $(error LLVM is not built in $(LLVM_CACHE); run setup.sh (Windows: setup.bat))
    endif
  endif
  MODE     := release-llvm
  CFLAGS   += -DCOIL_BUNDLED_LLVM
  CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Werror -fno-rtti -fno-exceptions -Icompiler/include \
              -isystem $(LLVM_DIR)/include -DCOIL_BUNDLED_LLVM -MMD -MP
  LLVM_LIBS := -L$(LLVM_DIR)/lib $(patsubst $(LLVM_DIR)/lib/lib%.a,-l%,$(wildcard $(LLVM_DIR)/lib/*.a))
  ifeq ($(OS_NAME),Darwin)
    LLVM_CXX := clang++
    LDFLAGS  += -Wl,-dead_strip
    LDLIBS   := $(LLVM_LIBS)
  else ifeq ($(OS_NAME),Windows)
    LLVM_CXX := clang++
    LDFLAGS  += -static -Wl,--gc-sections -Wl,--icf=safe -s
    LDLIBS   := -Wl,--start-group $(LLVM_LIBS) -Wl,--end-group \
                -lversion -lpsapi -lshell32 -lole32 -luuid -ladvapi32 -lws2_32 -lntdll
  else
    LLVM_CXX := $(LLVM_DIR)/bin/clang++
    LDFLAGS  += -fuse-ld=lld -static-libstdc++ -static-libgcc -Wl,--gc-sections -Wl,--icf=safe -s
    LDLIBS   := -Wl,--start-group $(LLVM_LIBS) -Wl,--end-group -lpthread -ldl -lm
  endif
  LINK     := $(LLVM_CXX)
  COIL_LIB := lib/.coil-key-$(OS_NAME)
else
  LINK     := $(CC)
endif

# A checkout can be built by Windows and by WSL.
ifeq ($(OS_NAME),Windows)
  MODE := $(MODE)-windows
endif

SRC_DIR := compiler/src
OBJ_DIR := build/$(MODE)
BIN     := bin/coil$(EXE)
STAMP   := build/.mode-$(MODE)

SRCS := $(wildcard $(SRC_DIR)/*.c)
OBJS := $(SRCS:$(SRC_DIR)/%.c=$(OBJ_DIR)/%.o)
ifeq ($(LLVM),1)
  OBJS += $(OBJ_DIR)/toolchain.o
endif
ifeq ($(OS_NAME),Windows)
  OBJS += $(OBJ_DIR)/coil.res.o
endif

.PHONY: all test clean llvm

all: $(BIN)

# The stamp is recreated when switching modes, forcing a relink.
$(BIN): $(OBJS) $(STAMP) $(LLVM_KEY) $(COIL_LIB)
	@mkdir -p $(dir $@)
	$(LINK) $(LDFLAGS) $(OBJS) $(LDLIBS) -o $@

# The headers and libraries coil compiles programs with, expected beside bin/.
# Windows' and Linux's have different names, so they can share a lib/.
ifeq ($(LLVM),1)
$(COIL_LIB): $(LIB_KEY)
	@mkdir -p lib
	cp -R $(dir $(LIB_KEY))* lib
	@touch $@
endif

$(OBJ_DIR)/coil.res.o: compiler/coil.rc compiler/coil.manifest
	@mkdir -p $(dir $@)
	windres -Icompiler $< -o $@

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
	@exec bash tests/run.sh

# Built outside the repository: see vendor/common.sh.
llvm:
	@exec bash vendor/build-llvm.sh
	@exec bash vendor/build-targets.sh

clean:
	rm -rf build lib $(BIN)

-include $(OBJS:.o=.d)
