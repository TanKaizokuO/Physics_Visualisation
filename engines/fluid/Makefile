CC      ?= gcc
CFLAGS  ?= -O3 -march=native
WARN    := -std=c11 -Wall -Wextra -Wshadow
CFLAGS  += $(WARN) -fopenmp-simd -fno-math-errno -fno-trapping-math -MMD -MP
RAYLIB_DIR := third_party/raylib
RAYLIB  := $(RAYLIB_DIR)/src
RAYLIB_TAG := 6.2
CORE    := pool fluid grid forces scenes interact bodies
CPU     ?= 0
THREADS ?= 1
CFLAGS  += -pthread
LDLIBS_X11 := -lGL -lm -lpthread -ldl -lrt -lX11
TEST_WRAP  := -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc

# Quality level (src/params.h): LEVEL=0 (Low), 1 (Medium) or 2 (High) builds
# everything with -DFLUID_LEVEL=$(LEVEL) into build-l$(LEVEL)/, and the window
# program as fluid-l$(LEVEL). Without LEVEL nothing changes: High, in build/.
LEVEL   ?=
ifneq ($(LEVEL),)
B          := build-l$(LEVEL)
PROG       := fluid-l$(LEVEL)
LEVEL_FLAG := -DFLUID_LEVEL=$(LEVEL)
else
B          := build
PROG       := fluid
LEVEL_FLAG :=
endif
OBJ     := $(CORE:%=$(B)/%.o)

all: $(PROG)

$(PROG): $(B)/main.o $(B)/render.o $(OBJ) $(RAYLIB)/libraylib.a
	$(CC) -o $@ $^ $(LDLIBS_X11)

# The same sources at the finer spacing, with their own object files.
FINE_OBJ := $(CORE:%=build-fine/%.o)
fluid-fine: build-fine/main.o build-fine/render.o $(FINE_OBJ) $(RAYLIB)/libraylib.a
	$(CC) -o $@ $^ $(LDLIBS_X11)
build-fine/main.o build-fine/render.o: CFLAGS += -isystem $(RAYLIB)
build-fine/main.o build-fine/render.o: | $(RAYLIB)/raylib.h
build-fine/%.o: src/%.c Makefile | build-fine
	$(CC) $(CFLAGS) -DFINE -c -o $@ $<
build-fine/test_fluid: tests/test_fluid.c $(FINE_OBJ)
	$(CC) $(CFLAGS) -DFINE -o $@ $^ -lm -pthread $(TEST_WRAP)
build-fine/bench: bench/bench.c $(FINE_OBJ)
	$(CC) $(CFLAGS) -DFINE -o $@ $^ -lm -pthread

$(B)/main.o $(B)/render.o: CFLAGS += -isystem $(RAYLIB)
$(B)/main.o $(B)/render.o: | $(RAYLIB)/raylib.h
$(B)/%.o: src/%.c Makefile | $(B)
	$(CC) $(CFLAGS) $(LEVEL_FLAG) -c -o $@ $<
$(B)/test_fluid: tests/test_fluid.c $(OBJ)
	$(CC) $(CFLAGS) $(LEVEL_FLAG) -o $@ $^ -lm -pthread $(TEST_WRAP)
$(B)/bench: bench/bench.c $(OBJ)
	$(CC) $(CFLAGS) $(LEVEL_FLAG) -o $@ $^ -lm -pthread

# For CPUs without AVX2: the scalar loops, with no -march flag at all (and AVX2
# switched off on x86, whatever the compiler's default target). FLUID_REQUIRE_SCALAR
# makes params.h stop the build if AVX2 code could still be picked up.
SCALAR_CFLAGS := -O3 $(WARN) -fopenmp-simd -fno-math-errno -fno-trapping-math -MMD -MP -pthread \
                 -DFLUID_REQUIRE_SCALAR
ifneq ($(filter x86_64% amd64% i386% i486% i586% i686%,$(shell $(CC) -dumpmachine)),)
SCALAR_CFLAGS += -mno-avx2 -mno-fma
endif
SB         := $(B)-scalar
SCALAR_OBJ := $(CORE:%=$(SB)/%.o)
$(SB)/%.o: src/%.c Makefile | $(SB)
	$(CC) $(SCALAR_CFLAGS) $(LEVEL_FLAG) -c -o $@ $<
$(SB)/test_fluid: tests/test_fluid.c $(SCALAR_OBJ)
	$(CC) $(SCALAR_CFLAGS) $(LEVEL_FLAG) -o $@ $^ -lm -pthread $(TEST_WRAP)
$(SB)/bench: bench/bench.c $(SCALAR_OBJ)
	$(CC) $(SCALAR_CFLAGS) $(LEVEL_FLAG) -o $@ $^ -lm -pthread
scalar: $(SB)/test_fluid $(SB)/bench

$(B) build-fine $(SB):
	mkdir -p $@

# raylib is fetched at its pinned release the first time a window program is
# built, instead of being stored in the repository (ENG-10).
$(RAYLIB)/raylib.h:
	git clone --depth 1 --branch $(RAYLIB_TAG) https://github.com/raysan5/raylib $(RAYLIB_DIR)
$(RAYLIB)/libraylib.a: | $(RAYLIB)/raylib.h
	$(MAKE) -C $(RAYLIB) PLATFORM=PLATFORM_DESKTOP RAYLIB_LIBTYPE=STATIC

run: $(PROG)
	./$(PROG)
# Independent checks run side by side: make -j6 test
CHECKS := fall grid kernel simd threads still front tools sleep dam drop abuse-1 abuse-2 abuse-3 abuse-4 abuse-5 bodies
test: $(CHECKS:%=check-%)
$(CHECKS:%=check-%): check-%: $(B)/test_fluid
	@./$(B)/test_fluid --threads $(THREADS) $(subst -, ,$*) > $(B)/$*.log; r=$$?; cat $(B)/$*.log; exit $$r
# The same checks on the scalar build.
test-scalar: $(CHECKS:%=scalar-%)
$(CHECKS:%=scalar-%): scalar-%: $(SB)/test_fluid
	@./$(SB)/test_fluid --threads $(THREADS) $(subst -, ,$*) > $(SB)/$*.log; r=$$?; cat $(SB)/$*.log; exit $$r
# The checks that depend on the particle spacing, at the finer one.
FINE_CHECKS := grid simd threads still front dam bodies
test-fine: $(FINE_CHECKS:%=fine-%)
$(FINE_CHECKS:%=fine-%): fine-%: build-fine/test_fluid
	@./build-fine/test_fluid --threads 4 $* > build-fine/$*.log; r=$$?; cat build-fine/$*.log; exit $$r
# One thread is pinned to one core. More threads are left to the scheduler and
# timed by the wall clock.
bench: $(B)/bench
ifeq ($(THREADS),1)
	taskset -c $(CPU) ./$(B)/bench
else
	./$(B)/bench --threads $(THREADS)
endif
bench-fine: build-fine/bench
	for t in 1 2 4; do ./build-fine/bench --wall --threads $$t || exit 1; done

# Every build that needs no window, at every level: what CI should compile.
compile-all:
	$(MAKE) build/test_fluid build/bench build-fine/test_fluid build-fine/bench scalar
	$(MAKE) LEVEL=0 build-l0/test_fluid build-l0/bench
	$(MAKE) LEVEL=1 build-l1/test_fluid build-l1/bench

clean:
	rm -rf build build-fine build-scalar build-l0 build-l1 build-l2 build-l0-scalar build-l1-scalar \
	       build-l2-scalar fluid fluid-fine fluid-l0 fluid-l1 fluid-l2

.PHONY: all run test test-scalar test-fine bench bench-fine scalar compile-all clean \
        $(CHECKS:%=check-%) $(CHECKS:%=scalar-%) $(FINE_CHECKS:%=fine-%)
-include $(wildcard build/*.d build-fine/*.d build-l*/*.d build*-scalar/*.d)
