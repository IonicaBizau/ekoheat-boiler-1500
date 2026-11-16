# Build the AVR32 SLEIGH spec and the DTX9003 emulator.
# Needs Ghidra's native decompiler sources (Apache-2.0) in $(GHIDRA_SRC)
# and SDL2 (brew install sdl2).

GHIDRA_SRC ?= ../analysis/ghidra/native-src
SDK := $(shell xcrun --show-sdk-path 2>/dev/null)
CXX := clang++
CXXFLAGS := -std=c++17 -O2 -Wall -Wno-sign-compare -Wno-unused-variable \
	-isystem $(SDK)/usr/include/c++/v1 -I$(GHIDRA_SRC)
SDL_CFLAGS := $(shell sdl2-config --cflags)
SDL_LIBS := $(shell sdl2-config --libs)

CORE := xml marshal space float address pcoderaw translate opcodes globalcontext
SLEIGH := sleigh pcodeparse pcodecompile sleighbase slghsymbol slghpatexpress \
	slghpattern semantics context slaformat compression filemanage
SLACOMP := slgh_compile slghparse slghscan
LIB := $(CORE) $(SLEIGH) loadimage opbehavior

B := build
LIB_OBJS := $(LIB:%=$(B)/gh/%.o)
COMP_OBJS := $(CORE:%=$(B)/gh/%.o) $(SLEIGH:%=$(B)/gh/%.o) $(SLACOMP:%=$(B)/gh/%.o)
EMU_SRCS := $(wildcard src/*.cc)
EMU_OBJS := $(EMU_SRCS:src/%.cc=$(B)/emu/%.o)

all: $(B)/avr32a.sla ekoemu

$(B)/gh/%.o: $(GHIDRA_SRC)/%.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(B)/sleigh: $(COMP_OBJS)
	$(CXX) -o $@ $^ -lz

$(B)/avr32a.sla: $(B)/sleigh $(wildcard spec/*.slaspec spec/*.sinc)
	$(B)/sleigh spec/avr32a.slaspec $@

$(B)/emu/%.o: src/%.cc $(wildcard src/*.hh)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(SDL_CFLAGS) -c $< -o $@

ekoemu: $(EMU_OBJS) $(LIB_OBJS)
	$(CXX) -o $@ $^ -lz $(SDL_LIBS)

clean:
	rm -rf $(B) ekoemu

.PHONY: all clean
