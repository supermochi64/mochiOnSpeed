# Used by ./mos, you normally do not call make yourself.
-include build/config.mk
CXX_ ?= clang++
FLAGS = -std=c++20 -march=native -fomit-frame-pointer -Ibuild -w
LIBS  = -ldl -lpthread -rdynamic
HEAD  = core/nes.h core/hash.h core/search.h core/cpu.h core/stir.h

all: build/libnes.a build/mostool

build/ops.inc: tools/ops.py
	@mkdir -p build
	python3 tools/ops.py $@

build/core.o: core/core.cpp core/spin.inc build/ops.inc $(HEAD)
	$(CXX_) $(FLAGS) -O3 -fno-exceptions -c $< -o $@

build/libnes.a: build/core.o
	@rm -f $@
	ar rcs $@ $<

build/mostool: tools/mostool.cpp build/libnes.a $(HEAD)
	$(CXX_) $(FLAGS) -O2 $< build/libnes.a -o $@ $(LIBS)

# one search program per part of a game: games/NAME/work/PART.cpp -> games/NAME/work/PART
games/%: games/%.cpp build/libnes.a $(HEAD)
	$(CXX_) $(FLAGS) -I. -O2 $< build/libnes.a -o $@ $(LIBS)

.PHONY: all
.SECONDARY:
