CC      ?= gcc
CFLAGS  ?= -O3 -march=native
CFLAGS  += -std=c11 -Wall -Wextra -Wshadow -fopenmp-simd -fno-math-errno -fno-trapping-math -MMD -MP
RAYLIB  := third_party/raylib/src
CORE    := pool fluid grid forces scenes interact bodies
OBJ     := $(CORE:%=build/%.o)
CPU     ?= 0
THREADS ?= 1
CFLAGS  += -pthread

all: fluid

fluid: build/main.o build/render.o $(OBJ) $(RAYLIB)/libraylib.a
	$(CC) -o $@ $^ -lGL -lm -lpthread -ldl -lrt -lX11

# The same sources at the finer spacing, with their own object files.
FINE_OBJ := $(CORE:%=build-fine/%.o)
fluid-fine: build-fine/main.o build-fine/render.o $(FINE_OBJ) $(RAYLIB)/libraylib.a
	$(CC) -o $@ $^ -lGL -lm -lpthread -ldl -lrt -lX11
build-fine/main.o build-fine/render.o: CFLAGS += -isystem $(RAYLIB)
build-fine/%.o: src/%.c Makefile | build-fine
	$(CC) $(CFLAGS) -DFINE -c -o $@ $<
build-fine/test_fluid: tests/test_fluid.c $(FINE_OBJ)
	$(CC) $(CFLAGS) -DFINE -o $@ $^ -lm -pthread -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc
build-fine/bench: bench/bench.c $(FINE_OBJ)
	$(CC) $(CFLAGS) -DFINE -o $@ $^ -lm -pthread

build/main.o build/render.o: CFLAGS += -isystem $(RAYLIB)
build/%.o: src/%.c Makefile | build
	$(CC) $(CFLAGS) -c -o $@ $<
build/test_fluid: tests/test_fluid.c $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^ -lm -pthread -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc
build/bench: bench/bench.c $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^ -lm -pthread
build build-fine:
	mkdir -p $@

$(RAYLIB)/libraylib.a:
	$(MAKE) -C $(RAYLIB) PLATFORM=PLATFORM_DESKTOP RAYLIB_LIBTYPE=STATIC

run: fluid
	./fluid
# Independent checks run side by side: make -j6 test
CHECKS := fall grid kernel simd threads still front tools sleep dam drop abuse-1 abuse-2 abuse-3 abuse-4 abuse-5 bodies
test: $(CHECKS:%=check-%)
$(CHECKS:%=check-%): check-%: build/test_fluid
	@./build/test_fluid --threads $(THREADS) $(subst -, ,$*) > build/$*.log; r=$$?; cat build/$*.log; exit $$r
# The checks that depend on the particle spacing, at the finer one.
FINE_CHECKS := grid simd threads still front dam bodies
test-fine: $(FINE_CHECKS:%=fine-%)
$(FINE_CHECKS:%=fine-%): fine-%: build-fine/test_fluid
	@./build-fine/test_fluid --threads 4 $* > build-fine/$*.log; r=$$?; cat build-fine/$*.log; exit $$r
# One thread is pinned to one core. More threads are left to the scheduler and
# timed by the wall clock.
bench: build/bench
ifeq ($(THREADS),1)
	taskset -c $(CPU) ./build/bench
else
	./build/bench --threads $(THREADS)
endif
bench-fine: build-fine/bench
	for t in 1 2 4; do ./build-fine/bench --wall --threads $$t || exit 1; done

clean:
	rm -rf build build-fine fluid fluid-fine

.PHONY: all run test test-fine bench bench-fine clean $(CHECKS:%=check-%) $(FINE_CHECKS:%=fine-%)
-include $(wildcard build/*.d build-fine/*.d)
