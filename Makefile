# Physics_Engines_Demo: every build command.
#
# The conventions are in CLAUDE.md ("Build conventions") and docs/SPEC.md
# section 7. A *build* is one demo, or one variant of a demo (water-low,
# water-medium, ...). Each build compiles everything it needs, its engine
# included, into its own object folder, so variant flags never leak between
# builds:  build/obj/native/<build>/...  and  build/obj/web/<build>/...
#
#   make native            viewers                 build/native/<build>
#   make tests-build       test programs           build/native/test-<build>, iface-<build>
#   make test              runs them natively      results/<build>-native.json
#   make web               modules, then the site  build/web/demos/ -> dist/
#   make web-tests-build   tests for Node          build/web/test-<build>.js, iface-<build>.js
#   make test-web          runs them in Node       results/<build>-wasm.json
#   make parity            circles: native hash against wasm hash (SPEC 12.3)
#   make serve             serves dist/ with the headers from web/_headers
#   make smoke             headless Chrome loads every demo in dist/   build/shots/*.png
#   make shots-native      each native viewer saves one frame          build/shots/native-*.png
#   make bench             times each build natively (bench-web: in Node)
#   make help              lists every target, including the per-build ones
#
# Overrides: DEMO_DIRS (the demos/<name> folders to read), ENGINE_MKS, CC,
# EMCC, NODE, RESULTS_DIR, IFACE_ARGS, BENCH_ARGS, HERO, PORT, SHOT_DIR,
# SHOT_FRAMES, SMOKE_ARGS.

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:
.SUFFIXES:
MAKEFLAGS += --no-builtin-rules

# ---- Tools --------------------------------------------------------------------

CC        ?= cc
EMCC      ?= emcc
NODE      ?= node
# Use node's full path. GNU make 4.3 (Ubuntu 24.04) runs a plain recipe line
# without a shell and stops at the first PATH entry holding anything called
# "node": emsdk_env.sh puts the emsdk folder, which has a node/ folder, first,
# so a bare "node" fails with "Permission denied". The shell skips folders.
NODE      := $(or $(shell command -v $(NODE) 2>/dev/null),$(NODE))
SIZE      ?= size
# llvm-size reads WebAssembly objects; prefer the one that ships with emsdk.
WASM_SIZE ?= $(firstword $(wildcard $(EMSDK)/upstream/bin/llvm-size) llvm-size)

# Pinned Emscripten version (BLD-1), shared with CI.
EMSDK_VERSION := $(strip $(file < tools/emsdk-version))
COMMIT        := $(shell git rev-parse --short --verify -q HEAD 2>/dev/null || echo unknown)

# ---- Paths --------------------------------------------------------------------

OBJ_DIR     := build/obj
NATIVE_DIR  := build/native
WEB_DIR     := build/web
MODULE_DIR  := $(WEB_DIR)/demos
BENCH_DIR   := build/bench
DIST        := dist
RESULTS_DIR ?= results
RAYLIB_SRC  := build/_deps/raylib/src
RAYLIB_LIB  := $(RAYLIB_SRC)/libraylib.a
COMMIT_FILE := build/commit.txt
SIZE_REPORT := build/size-report.json

HERO       ?= water-medium
PORT       ?= 8080
SHOT_DIR    ?= build/shots
SHOT_FRAMES ?= 180
SMOKE_ARGS  ?=
IFACE_ARGS ?=
BENCH_ARGS ?=

# ---- Flags --------------------------------------------------------------------

# Demo, shared, native and tools code: strict C11, warnings are errors (BLD-6).
# -ffp-contract=off keeps native rounding the same as WebAssembly's.
STRICT        := -std=c11 -Wall -Wextra -Wshadow -Werror -ffp-contract=off
NATIVE_STRICT := $(STRICT) -O2
WEB_STRICT    := $(STRICT) -O3 -msimd128
# Engine code gets its engine.mk flags on top of these; its warnings stay warnings.
NATIVE_ENGINE := -std=c11 -O3 -Wall -Wextra
WEB_ENGINE    := -std=c11 -O3 -msimd128 -Wall -Wextra
DEPFLAGS      := -MMD -MP

# Never in any build (BLD-4). Relaxed SIMD is also refused for circles (BLD-3).
BANNED_FLAGS := -ffast-math -Ofast -funsafe-math-optimizations -fassociative-math -freciprocal-math

VIEWER_LDLIBS := -lGL -lm -lpthread -ldl -lrt -lX11
# The interface test counts allocations after demo_init (MEM-2) through these
# wrappers, defined in tools/iface_test.c.
WRAP_ALLOC := -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=aligned_alloc,--wrap=posix_memalign

# WebAssembly modules: the flags in CLAUDE.md (MEM-1, MEM-4, BLD-5), plus
# DYNAMIC_EXECUTION=0 so the glue never needs eval under the page's CSP
# (script-src 'self' 'wasm-unsafe-eval', HST-6).
STACK_SIZE   := 262144
DEMO_EXPORTS := _demo_abi,_demo_info,_demo_init,_demo_advance,_demo_pointer,_demo_set_param,_demo_get_param,_demo_action,_demo_frame
# $(call module_flags,<memory MB>)
module_flags = -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createDemo -sENVIRONMENT=web,worker,node \
  -sALLOW_MEMORY_GROWTH=0 -sINITIAL_MEMORY=$(1)MB -sSTACK_SIZE=$(STACK_SIZE) -sFILESYSTEM=0 \
  -sDYNAMIC_EXECUTION=0 -sEXPORTED_FUNCTIONS=$(DEMO_EXPORTS) \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAP32,HEAPF32,UTF8ToString

# A threaded module (-pthread in <demo>_VARIANT_LDFLAGS_WEB_<variant>) starts each
# pthread as a Worker running its own .mjs, which Emscripten names by the output
# file: new URL("<build>.mjs", import.meta.url). tools/build_site.mjs puts a hash
# in that name but cannot rewrite a file's reference to itself, so point the
# Worker at the module's own URL. Fails if Emscripten writes that line differently.
# $(call pthread_self_url,<build>)
pthread_self_url = sed -i.bak 's|new URL("$(1)\.mjs",import\.meta\.url)|new URL(import.meta.url)|g' $(MODULE_DIR)/$(1).mjs && \
  rm -f $(MODULE_DIR)/$(1).mjs.bak && grep -q 'new Worker(new URL(import\.meta\.url)' $(MODULE_DIR)/$(1).mjs && \
  ! grep -q '"$(1)\.mjs"' $(MODULE_DIR)/$(1).mjs \
  || { echo "$(1): Emscripten's pthread Worker line changed; update pthread_self_url in the Makefile" >&2; \
       rm -f $(MODULE_DIR)/$(1).mjs $(MODULE_DIR)/$(1).wasm; exit 1; }

# Test programs in Node: real files (results.h writes JSON), real exit codes and
# the module's stack. tools/node_env.js passes RESULTS_DIR to getenv(). Physics
# tests and the benchmark may grow memory for their own data; the interface
# test keeps the module's fixed memory, so it sees what the page sees.
node_flags       = -sENVIRONMENT=node -sNODERAWFS=1 -sEXIT_RUNTIME=1 -sSTACK_SIZE=$(STACK_SIZE) --pre-js tools/node_env.js
node_test_flags  = $(node_flags) -sINITIAL_MEMORY=$(shell expr $(1) + 32)MB -sALLOW_MEMORY_GROWTH=1
node_iface_flags = $(node_flags) -sINITIAL_MEMORY=$(1)MB -sALLOW_MEMORY_GROWTH=0

# MEM-3: static state must fit in <demo>_MEMORY_MB minus the stack and this margin.
STATE_MARGIN_KB ?= 1024
export STATE_MARGIN_KB STACK_SIZE

# ---- Engines and demos ----------------------------------------------------------

DEMO_DIRS  ?= $(patsubst %/,%,$(wildcard demos/*/))
ENGINE_MKS ?= $(wildcard engines/*/engine.mk)
ENGINES    := $(foreach m,$(ENGINE_MKS),$(notdir $(patsubst %/,%,$(dir $(m)))))
ENGINE_VARS := SRC INC CFLAGS CFLAGS_NATIVE CFLAGS_WEB LDLIBS_NATIVE

-include $(ENGINE_MKS)

# An engine and a demo may share a name (engine "circles", demo "circles"), and
# both files may set <name>_CFLAGS. Keep each engine's settings as E_<engine>_*
# and clear <engine>_CFLAGS before the demo.mk files are read.
# Values are stripped: a comment after a value in Make leaves trailing spaces.
$(foreach e,$(ENGINES),$(foreach v,$(ENGINE_VARS),$(eval E_$(e)_$(v) := $$(strip $$($(e)_$(v))))))
$(foreach e,$(ENGINES),$(eval undefine $(e)_CFLAGS))

DEMOS :=
-include $(addsuffix /demo.mk,$(DEMO_DIRS))
DEMOS := $(sort $(DEMOS))

# A demo's folder is the one in DEMO_DIRS with its name.
$(foreach d,$(DEMO_DIRS),$(eval D_$(notdir $(d))_DIR := $(d)))

# Each demo's settings, stripped, as D_<demo>_*. Only these are used below.
define DEMO_template
$$(if $$(D_$(1)_DIR),,$$(error demo '$(1)' is in DEMOS but no folder demos/$(1) was read (DEMO_DIRS)))
D_$(1)_ENG      := $$(filter-out none,$$(strip $$($(1)_ENGINE)))
D_$(1)_EXTRA    := $$(strip $$($(1)_EXTRA_SRC))
D_$(1)_CFLAGS   := $$(strip $$($(1)_CFLAGS))
D_$(1)_VARIANTS := $$(strip $$($(1)_VARIANTS))
D_$(1)_MEM      := $$(strip $$($(1)_MEMORY_MB))
$$(foreach v,$$(D_$(1)_VARIANTS),$$(eval D_$(1)_VFLAGS_$$(v) := $$$$(strip $$$$($(1)_VARIANT_FLAGS_$$(v)))))
$$(foreach v,$$(D_$(1)_VARIANTS),$$(eval D_$(1)_VLDWEB_$$(v) := $$$$(strip $$$$($(1)_VARIANT_LDFLAGS_WEB_$$(v)))))
$$(if $$(D_$(1)_ENG),$$(if $$(E_$$(D_$(1)_ENG)_SRC),,$$(error demo '$(1)': engine '$$(D_$(1)_ENG)' has no $$(D_$(1)_ENG)_SRC; is engines/$$(D_$(1)_ENG)/engine.mk there?)))
ifeq ($$(D_$(1)_MEM),)
$$(warning demo '$(1)': $(1)_MEMORY_MB is not set in its demo.mk (MEM-1); using 32)
D_$(1)_MEM := 32
endif
endef
$(foreach d,$(DEMOS),$(eval $(call DEMO_template,$(d))))

# Build names: the demo, or <demo>-<variant> for each variant.
builds_of = $(if $(D_$(1)_VARIANTS),$(addprefix $(1)-,$(D_$(1)_VARIANTS)),$(1))
BUILDS := $(foreach d,$(DEMOS),$(call builds_of,$(d)))

# Filled in by BUILD_template, one entry per build.
VIEWERS        :=
TESTS_NATIVE   :=
IFACES_NATIVE  :=
BENCHES_NATIVE :=
CHECK_NATIVE   :=
MODULES        :=
TESTS_WEB      :=
IFACES_WEB     :=
BENCHES_WEB    :=
CHECK_WEB      :=
ALL_OBJS       :=

# ---- One build ---------------------------------------------------------------------
# $(1) build name, $(2) demo, $(3) variant (empty if none).
# Per-build variables are B_<build>_*, so they never clash with demo.mk or engine.mk names.

define BUILD_template
B_$(1)_DIR    := $$(D_$(2)_DIR)
B_$(1)_ENG    := $$(D_$(2)_ENG)
B_$(1)_MEM    := $$(D_$(2)_MEM)
B_$(1)_VFLAGS := $$(if $(3),$$(D_$(2)_VFLAGS_$(3)))
# Extra flags for this variant's WebAssembly links, after the usual ones
# (<demo>_VARIANT_LDFLAGS_WEB_<variant>, e.g. -pthread for water-high-mt).
B_$(1)_VLDWEB := $$(if $(3),$$(D_$(2)_VLDWEB_$(3)))

# Sources: the demo's own files (strict flags); extra files that live in an
# engine folder (engine flags plus the demo's include paths); the engine; the test.
B_$(1)_SRC_DEMO := $$(filter-out $$(B_$(1)_DIR)/test%.c,$$(wildcard $$(B_$(1)_DIR)/*.c)) \
                   $$(foreach f,$$(D_$(2)_EXTRA),$$(if $$(findstring engines/,$$(f)),,$$(f)))
B_$(1)_SRC_XENG := $$(foreach f,$$(D_$(2)_EXTRA),$$(if $$(findstring engines/,$$(f)),$$(f)))
B_$(1)_SRC_ENG  := $$(if $$(B_$(1)_ENG),$$(E_$$(B_$(1)_ENG)_SRC))
B_$(1)_SRC_TEST := $$(wildcard $$(B_$(1)_DIR)/test*.c)
B_$(1)_HDRS     := $$(wildcard shared/*.h $$(B_$(1)_DIR)/*.h)
B_$(1)_CONF     := Makefile $$(B_$(1)_DIR)/demo.mk $(ENGINE_MKS)

# Engine settings for this build (empty for engine "none").
B_$(1)_E_CFLAGS := $$(if $$(B_$(1)_ENG),$$(E_$$(B_$(1)_ENG)_CFLAGS))
B_$(1)_E_NATIVE := $$(if $$(B_$(1)_ENG),$$(E_$$(B_$(1)_ENG)_CFLAGS_NATIVE))
B_$(1)_E_WEB    := $$(if $$(B_$(1)_ENG),$$(E_$$(B_$(1)_ENG)_CFLAGS_WEB))
B_$(1)_E_INC    := $$(if $$(B_$(1)_ENG),$$(E_$$(B_$(1)_ENG)_INC))
B_$(1)_LDLIBS   := $$(if $$(B_$(1)_ENG),$$(E_$$(B_$(1)_ENG)_LDLIBS_NATIVE))

# Strict code sees engine headers as system headers, and the engine's -D/-U
# defines, so every file of the build agrees on the engine's structs.
B_$(1)_INC      := -Ishared -I$$(B_$(1)_DIR)
B_$(1)_DEFS     := $$(if $(3),-DDEMO_VARIANT=\"$(3)\")
B_$(1)_TOOLDEFS := -DDEMO_NAME=\"$(2)\" -DDEMO_RESULT_NAME=\"$(1)\"
B_$(1)_N_DEMO := $(NATIVE_STRICT) $$(B_$(1)_INC) $$(patsubst -I%,-isystem %,$$(B_$(1)_E_INC)) \
                 $$(filter -D% -U%,$$(B_$(1)_E_CFLAGS) $$(B_$(1)_E_NATIVE)) $$(D_$(2)_CFLAGS) $$(B_$(1)_VFLAGS) $$(B_$(1)_DEFS)
B_$(1)_W_DEMO := $(WEB_STRICT) $$(B_$(1)_INC) $$(patsubst -I%,-isystem %,$$(B_$(1)_E_INC)) \
                 $$(filter -D% -U%,$$(B_$(1)_E_CFLAGS) $$(B_$(1)_E_WEB)) $$(D_$(2)_CFLAGS) $$(B_$(1)_VFLAGS) $$(B_$(1)_DEFS)
B_$(1)_N_ENG  := $(NATIVE_ENGINE) $$(B_$(1)_E_CFLAGS) $$(B_$(1)_E_NATIVE) $$(B_$(1)_E_INC) $$(B_$(1)_VFLAGS)
B_$(1)_W_ENG  := $(WEB_ENGINE) $$(B_$(1)_E_CFLAGS) $$(B_$(1)_E_WEB) $$(B_$(1)_E_INC) $$(B_$(1)_VFLAGS)
B_$(1)_N_XENG := $$(B_$(1)_N_ENG) $$(B_$(1)_INC) $$(D_$(2)_CFLAGS) $$(B_$(1)_DEFS)
B_$(1)_W_XENG := $$(B_$(1)_W_ENG) $$(B_$(1)_INC) $$(D_$(2)_CFLAGS) $$(B_$(1)_DEFS)

$$(if $$(filter $(BANNED_FLAGS),$$(B_$(1)_N_DEMO) $$(B_$(1)_W_DEMO) $$(B_$(1)_N_ENG) $$(B_$(1)_W_ENG)),\
  $$(error $(1): $$(filter $(BANNED_FLAGS),$$(B_$(1)_N_DEMO) $$(B_$(1)_W_DEMO) $$(B_$(1)_N_ENG) $$(B_$(1)_W_ENG)) is not allowed (BLD-4)))
$$(if $$(and $$(filter circles,$$(B_$(1)_ENG)),$$(filter -mrelaxed-simd,$$(B_$(1)_W_DEMO) $$(B_$(1)_W_ENG))),\
  $$(error $(1): no relaxed SIMD for the circle engine (BLD-3)))

# Objects, one folder per build and platform.
B_$(1)_N_OBJ_DEMO := $$(patsubst %.c,$(OBJ_DIR)/native/$(1)/%.o,$$(B_$(1)_SRC_DEMO))
B_$(1)_N_OBJ_XENG := $$(patsubst %.c,$(OBJ_DIR)/native/$(1)/%.o,$$(B_$(1)_SRC_XENG))
B_$(1)_N_OBJ_ENG  := $$(patsubst %.c,$(OBJ_DIR)/native/$(1)/%.o,$$(B_$(1)_SRC_ENG))
B_$(1)_N_OBJS     := $$(B_$(1)_N_OBJ_DEMO) $$(B_$(1)_N_OBJ_XENG) $$(B_$(1)_N_OBJ_ENG)
B_$(1)_W_OBJ_DEMO := $$(patsubst %.c,$(OBJ_DIR)/web/$(1)/%.o,$$(B_$(1)_SRC_DEMO))
B_$(1)_W_OBJ_XENG := $$(patsubst %.c,$(OBJ_DIR)/web/$(1)/%.o,$$(B_$(1)_SRC_XENG))
B_$(1)_W_OBJ_ENG  := $$(patsubst %.c,$(OBJ_DIR)/web/$(1)/%.o,$$(B_$(1)_SRC_ENG))
B_$(1)_W_OBJS     := $$(B_$(1)_W_OBJ_DEMO) $$(B_$(1)_W_OBJ_XENG) $$(B_$(1)_W_OBJ_ENG)
B_$(1)_N_TOOL     := $(OBJ_DIR)/native/$(1)/tools
B_$(1)_W_TOOL     := $(OBJ_DIR)/web/$(1)/tools

ALL_OBJS += $$(B_$(1)_N_OBJS) $$(B_$(1)_W_OBJS) $(OBJ_DIR)/native/$(1)/native/viewer.o \
            $$(B_$(1)_N_TOOL)/iface_test.o $$(B_$(1)_N_TOOL)/bench_demo.o \
            $$(B_$(1)_W_TOOL)/iface_test.o $$(B_$(1)_W_TOOL)/bench_demo.o

# -- Native compile --
ifneq ($$(strip $$(B_$(1)_N_OBJ_DEMO)),)
$$(B_$(1)_N_OBJ_DEMO): $(OBJ_DIR)/native/$(1)/%.o: %.c $$(B_$(1)_CONF)
	@mkdir -p $$(@D)
	$$(CC) $$(B_$(1)_N_DEMO) $(DEPFLAGS) -c $$< -o $$@
endif
ifneq ($$(strip $$(B_$(1)_N_OBJ_XENG)),)
$$(B_$(1)_N_OBJ_XENG): $(OBJ_DIR)/native/$(1)/%.o: %.c $$(B_$(1)_CONF)
	@mkdir -p $$(@D)
	$$(CC) $$(B_$(1)_N_XENG) $(DEPFLAGS) -c $$< -o $$@
endif
ifneq ($$(strip $$(B_$(1)_N_OBJ_ENG)),)
$$(B_$(1)_N_OBJ_ENG): $(OBJ_DIR)/native/$(1)/%.o: %.c $$(B_$(1)_CONF)
	@mkdir -p $$(@D)
	$$(CC) $$(B_$(1)_N_ENG) $(DEPFLAGS) -c $$< -o $$@
endif

# -- Native programs: viewer, physics test, interface test, benchmark --
$(OBJ_DIR)/native/$(1)/native/viewer.o: native/viewer.c Makefile | $(RAYLIB_LIB)
	@mkdir -p $$(@D)
	$$(CC) $(NATIVE_STRICT) -Ishared -Itools -isystem $(RAYLIB_SRC) $$(B_$(1)_TOOLDEFS) $(DEPFLAGS) -c $$< -o $$@

$(NATIVE_DIR)/$(1): $$(B_$(1)_N_OBJS) $(OBJ_DIR)/native/$(1)/native/viewer.o $(RAYLIB_LIB)
	@mkdir -p $$(@D)
	$$(CC) -o $$@ $$(B_$(1)_N_OBJS) $(OBJ_DIR)/native/$(1)/native/viewer.o $(RAYLIB_LIB) $(VIEWER_LDLIBS) $$(B_$(1)_LDLIBS)
	@sh tools/state_size.sh $(1) native 0 "$$(SIZE)" $$(B_$(1)_N_OBJS)

ifneq ($$(strip $$(B_$(1)_SRC_TEST)),)
$(NATIVE_DIR)/test-$(1): $$(B_$(1)_SRC_TEST) $$(B_$(1)_N_OBJS) $$(B_$(1)_HDRS) $(COMMIT_FILE)
	@mkdir -p $$(@D)
	$$(CC) $$(B_$(1)_N_DEMO) -DDEMO_BUILD_KIND=\"native\" -DDEMO_COMMIT=\"$(COMMIT)\" \
	  -o $$@ $$(B_$(1)_SRC_TEST) $$(B_$(1)_N_OBJS) -lm $$(B_$(1)_LDLIBS)
TESTS_NATIVE += $(NATIVE_DIR)/test-$(1)
CHECK_NATIVE += check-test-$(1)
endif

$$(B_$(1)_N_TOOL)/iface_test.o: tools/iface_test.c Makefile
	@mkdir -p $$(@D)
	$$(CC) $$(B_$(1)_N_DEMO) -Itools $$(B_$(1)_TOOLDEFS) $(DEPFLAGS) -c $$< -o $$@
$(NATIVE_DIR)/iface-$(1): $$(B_$(1)_N_TOOL)/iface_test.o $$(B_$(1)_N_OBJS)
	@mkdir -p $$(@D)
	$$(CC) -o $$@ $$(B_$(1)_N_TOOL)/iface_test.o $$(B_$(1)_N_OBJS) $(WRAP_ALLOC) -lm $$(B_$(1)_LDLIBS)

$$(B_$(1)_N_TOOL)/bench_demo.o: tools/bench_demo.c Makefile
	@mkdir -p $$(@D)
	$$(CC) $$(B_$(1)_N_DEMO) -Itools $$(B_$(1)_TOOLDEFS) -DDEMO_BUILD_KIND=\"native\" $(DEPFLAGS) -c $$< -o $$@
$(NATIVE_DIR)/bench-$(1): $$(B_$(1)_N_TOOL)/bench_demo.o $$(B_$(1)_N_OBJS)
	@mkdir -p $$(@D)
	$$(CC) -o $$@ $$(B_$(1)_N_TOOL)/bench_demo.o $$(B_$(1)_N_OBJS) -lm $$(B_$(1)_LDLIBS)

VIEWERS        += $(NATIVE_DIR)/$(1)
IFACES_NATIVE  += $(NATIVE_DIR)/iface-$(1)
BENCHES_NATIVE += $(NATIVE_DIR)/bench-$(1)
CHECK_NATIVE   += check-iface-$(1)

# -- WebAssembly compile --
ifneq ($$(strip $$(B_$(1)_W_OBJ_DEMO)),)
$$(B_$(1)_W_OBJ_DEMO): $(OBJ_DIR)/web/$(1)/%.o: %.c $$(B_$(1)_CONF) | check-emcc
	@mkdir -p $$(@D)
	$$(EMCC) $$(B_$(1)_W_DEMO) $(DEPFLAGS) -c $$< -o $$@
endif
ifneq ($$(strip $$(B_$(1)_W_OBJ_XENG)),)
$$(B_$(1)_W_OBJ_XENG): $(OBJ_DIR)/web/$(1)/%.o: %.c $$(B_$(1)_CONF) | check-emcc
	@mkdir -p $$(@D)
	$$(EMCC) $$(B_$(1)_W_XENG) $(DEPFLAGS) -c $$< -o $$@
endif
ifneq ($$(strip $$(B_$(1)_W_OBJ_ENG)),)
$$(B_$(1)_W_OBJ_ENG): $(OBJ_DIR)/web/$(1)/%.o: %.c $$(B_$(1)_CONF) | check-emcc
	@mkdir -p $$(@D)
	$$(EMCC) $$(B_$(1)_W_ENG) $(DEPFLAGS) -c $$< -o $$@
endif

# -- WebAssembly module (the page's), then its state size (MEM-3) --
$(MODULE_DIR)/$(1).mjs $(MODULE_DIR)/$(1).wasm &: $$(B_$(1)_W_OBJS) | check-emcc
	@mkdir -p $$(@D)
	$$(EMCC) -O3 -msimd128 $$(call module_flags,$$(B_$(1)_MEM)) $$(B_$(1)_VLDWEB) -o $(MODULE_DIR)/$(1).mjs $$(B_$(1)_W_OBJS)
	$$(if $$(filter -pthread,$$(B_$(1)_VLDWEB)),@$$(call pthread_self_url,$(1)))
	@sh tools/state_size.sh $(1) wasm $$(B_$(1)_MEM) "$$(WASM_SIZE)" $$(B_$(1)_W_OBJS) \
	  || { rm -f $(MODULE_DIR)/$(1).mjs $(MODULE_DIR)/$(1).wasm; exit 1; }

# -- Node programs: physics test, interface test, benchmark --
ifneq ($$(strip $$(B_$(1)_SRC_TEST)),)
$(WEB_DIR)/test-$(1).js: $$(B_$(1)_SRC_TEST) $$(B_$(1)_W_OBJS) $$(B_$(1)_HDRS) tools/node_env.js $(COMMIT_FILE) | check-emcc $(WEB_DIR)/package.json
	$$(EMCC) $$(B_$(1)_W_DEMO) -DDEMO_BUILD_KIND=\"wasm\" -DDEMO_COMMIT=\"$(COMMIT)\" \
	  $$(call node_test_flags,$$(B_$(1)_MEM)) $$(B_$(1)_VLDWEB) -o $$@ $$(B_$(1)_SRC_TEST) $$(B_$(1)_W_OBJS)
TESTS_WEB += $(WEB_DIR)/test-$(1).js
CHECK_WEB += check-web-test-$(1)
endif

$$(B_$(1)_W_TOOL)/iface_test.o: tools/iface_test.c Makefile | check-emcc
	@mkdir -p $$(@D)
	$$(EMCC) $$(B_$(1)_W_DEMO) -Itools $$(B_$(1)_TOOLDEFS) $(DEPFLAGS) -c $$< -o $$@
$(WEB_DIR)/iface-$(1).js: $$(B_$(1)_W_TOOL)/iface_test.o $$(B_$(1)_W_OBJS) tools/node_env.js | check-emcc $(WEB_DIR)/package.json
	$$(EMCC) -O3 -msimd128 $$(call node_iface_flags,$$(B_$(1)_MEM)) $$(B_$(1)_VLDWEB) -o $$@ $$(B_$(1)_W_TOOL)/iface_test.o $$(B_$(1)_W_OBJS)

$$(B_$(1)_W_TOOL)/bench_demo.o: tools/bench_demo.c Makefile | check-emcc
	@mkdir -p $$(@D)
	$$(EMCC) $$(B_$(1)_W_DEMO) -Itools $$(B_$(1)_TOOLDEFS) -DDEMO_BUILD_KIND=\"wasm\" $(DEPFLAGS) -c $$< -o $$@
$(WEB_DIR)/bench-$(1).js: $$(B_$(1)_W_TOOL)/bench_demo.o $$(B_$(1)_W_OBJS) tools/node_env.js | check-emcc $(WEB_DIR)/package.json
	$$(EMCC) -O3 -msimd128 $$(call node_test_flags,$$(B_$(1)_MEM)) $$(B_$(1)_VLDWEB) -o $$@ $$(B_$(1)_W_TOOL)/bench_demo.o $$(B_$(1)_W_OBJS)

MODULES       += $(MODULE_DIR)/$(1).mjs
IFACES_WEB    += $(WEB_DIR)/iface-$(1).js
BENCHES_WEB   += $(WEB_DIR)/bench-$(1).js
CHECK_WEB     += check-web-iface-$(1)

# -- Running (cwd = repo root) --
.PHONY: check-test-$(1) check-iface-$(1) check-web-test-$(1) check-web-iface-$(1)
check-test-$(1): $(NATIVE_DIR)/test-$(1)
	@mkdir -p $(RESULTS_DIR)
	RESULTS_DIR=$(RESULTS_DIR) $(NATIVE_DIR)/test-$(1)
check-iface-$(1): $(NATIVE_DIR)/iface-$(1)
	$(NATIVE_DIR)/iface-$(1) $$(IFACE_ARGS)
check-web-test-$(1): $(WEB_DIR)/test-$(1).js
	@mkdir -p $(RESULTS_DIR)
	RESULTS_DIR=$(RESULTS_DIR) $$(NODE) $(WEB_DIR)/test-$(1).js
check-web-iface-$(1): $(WEB_DIR)/iface-$(1).js
	$$(NODE) $(WEB_DIR)/iface-$(1).js $$(IFACE_ARGS)

# -- Convenience: make native-<build>, run-<build>, test-<build>, web-<build>,
#    test-web-<build>, bench-<build> --
.PHONY: native-$(1) run-$(1) test-$(1) web-$(1) test-web-$(1) bench-$(1)
native-$(1): $(NATIVE_DIR)/$(1)
run-$(1): $(NATIVE_DIR)/$(1)
	$(NATIVE_DIR)/$(1)
test-$(1): $$(filter check-test-$(1),$$(CHECK_NATIVE)) check-iface-$(1)
web-$(1): $(MODULE_DIR)/$(1).mjs
test-web-$(1): $$(filter check-web-test-$(1),$$(CHECK_WEB)) check-web-iface-$(1)
bench-$(1): $(NATIVE_DIR)/bench-$(1)
	@mkdir -p $(BENCH_DIR)
	$(NATIVE_DIR)/bench-$(1) --commit $(COMMIT) --json $(BENCH_DIR)/$(1)-native.json $$(BENCH_ARGS)
endef

$(foreach d,$(DEMOS),$(if $(D_$(d)_VARIANTS),\
  $(foreach v,$(D_$(d)_VARIANTS),$(eval $(call BUILD_template,$(d)-$(v),$(d),$(v)))),\
  $(eval $(call BUILD_template,$(d),$(d),))))

# A demo with variants also gets the convenience targets for all of them at once.
define VARIANTS_template
.PHONY: native-$(1) test-$(1) web-$(1) test-web-$(1) bench-$(1)
native-$(1): $(addprefix native-,$(2))
test-$(1): $(addprefix test-,$(2))
web-$(1): $(addprefix web-,$(2))
test-web-$(1): $(addprefix test-web-,$(2))
bench-$(1): $(addprefix bench-,$(2))
endef
$(foreach d,$(DEMOS),$(if $(D_$(d)_VARIANTS),$(eval $(call VARIANTS_template,$(d),$(call builds_of,$(d))))))

-include $(patsubst %.o,%.d,$(ALL_OBJS))

# ---- Main targets ----------------------------------------------------------------

.PHONY: all native tests-build web-tests-build test test-run test-web test-web-run \
        web web-modules serve smoke shots-native bench bench-web parity clean distclean help check-emcc raylib FORCE

all: native tests-build

native: $(VIEWERS)

tests-build: $(TESTS_NATIVE) $(IFACES_NATIVE)

web-tests-build: $(TESTS_WEB) $(IFACES_WEB)

# Build every test first, then run them all. Both keep going past a failure
# (-k), so one demo that fails to build or to pass never hides the others'
# results; the exit status is non-zero if anything failed.
test:
	@$(MAKE) --no-print-directory -k tests-build; b=$$?; \
	  $(MAKE) --no-print-directory -k test-run; r=$$?; \
	  test $$b -eq 0 && test $$r -eq 0
test-run: $(CHECK_NATIVE)

test-web:
	@$(MAKE) --no-print-directory -k web-tests-build; b=$$?; \
	  $(MAKE) --no-print-directory -k test-web-run; r=$$?; \
	  test $$b -eq 0 && test $$r -eq 0
test-web-run: $(CHECK_WEB)

web-modules: $(MODULES)

# The site: web/ plus the modules and results, content-hashed, size-checked (SPEC 9.3).
web: web-modules
	$(NODE) tools/build_site.mjs --web web --modules $(MODULE_DIR) --results $(RESULTS_DIR) \
	  --out $(DIST) --hero $(HERO) --report $(SIZE_REPORT) --strict

serve:
	@test -f $(DIST)/index.html || { echo "serve: $(DIST)/index.html is missing; run 'make web' first" >&2; exit 1; }
	$(NODE) tools/serve.mjs $(DIST) --port $(PORT)

# Headless Chrome (google-chrome, or CHROME=...) loads every demo of the built
# site on a laptop and a phone viewport: no console errors, a canvas that is
# not blank, controls built, drags and every tool, action and scene tried.
# Screenshots and smoke.json go to $(SHOT_DIR). Run 'make web' first.
smoke:
	@test -f $(DIST)/index.html || { echo "smoke: $(DIST)/index.html is missing; run 'make web' first" >&2; exit 1; }
	$(NODE) tools/smoke.mjs --dist $(DIST) --out $(SHOT_DIR) $(SMOKE_ARGS)

# Screenshot tests: headless Chrome (SwiftShader) holds each demo of the built
# site at its first scene, seed 1, steps it a fixed number of times with the
# Step button and compares the canvas with tests/screenshots/<case>.png within
# a tolerance (tools/screenshots.mjs). On a failure the actual image and a diff
# go to $(SCREENSHOT_DIR). screenshots-update rewrites the stored images.
SCREENSHOT_DIR  ?= build/screenshots
SCREENSHOT_ARGS ?=
.PHONY: screenshots screenshots-update replays-update
screenshots:
	@test -f $(DIST)/index.html || { echo "screenshots: $(DIST)/index.html is missing; run 'make web' first" >&2; exit 1; }
	$(NODE) tools/screenshots.mjs --dist $(DIST) --out $(SCREENSHOT_DIR) $(SCREENSHOT_ARGS)
screenshots-update:
	@test -f $(DIST)/index.html || { echo "screenshots-update: $(DIST)/index.html is missing; run 'make web' first" >&2; exit 1; }
	$(NODE) tools/screenshots.mjs --dist $(DIST) --out $(SCREENSHOT_DIR) --update $(SCREENSHOT_ARGS)

# Each native viewer draws SHOT_FRAMES fixed steps of its first scene offscreen
# and saves $(SHOT_DIR)/native-<build>.png (needs a display: X11 or XWayland).
shots-native: $(VIEWERS)
	@mkdir -p $(SHOT_DIR)
	@for b in $(BUILDS); do \
	  $(NATIVE_DIR)/$$b --shot $(SHOT_DIR)/native-$$b.png $(SHOT_FRAMES) || exit 1; \
	done

# One build at a time, so timings do not disturb each other.
bench: $(BENCHES_NATIVE)
	@mkdir -p $(BENCH_DIR)
	@for b in $(BUILDS); do \
	  $(NATIVE_DIR)/bench-$$b --commit $(COMMIT) --json $(BENCH_DIR)/$$b-native.json $(BENCH_ARGS) || exit 1; \
	done

bench-web: $(BENCHES_WEB)
	@mkdir -p $(BENCH_DIR)
	@for b in $(BUILDS); do \
	  $(NODE) $(WEB_DIR)/bench-$$b.js --commit $(COMMIT) --json $(BENCH_DIR)/$$b-wasm.json $(BENCH_ARGS) || exit 1; \
	done

# Native against WebAssembly for circles (SPEC 12.3); run after test and test-web.
parity:
	$(NODE) tools/compare_hashes.mjs --native $(RESULTS_DIR)/circles-native.json \
	  --wasm $(RESULTS_DIR)/circles-wasm.json --out $(RESULTS_DIR)/circles-parity.json

# Replays every input log in tests/replays/ natively and rewrites its "hash"
# line (demos/circles/test.c). make test and make test-web then check both builds.
replays-update: $(NATIVE_DIR)/test-circles
	$(NATIVE_DIR)/test-circles --record-replays

# ---- Support ----------------------------------------------------------------------

$(RAYLIB_LIB):
	sh tools/fetch_raylib.sh
raylib: $(RAYLIB_LIB)

# Rewritten only when the commit changes, so tests relink only then.
$(COMMIT_FILE): FORCE
	@mkdir -p $(@D)
	@echo '$(COMMIT)' | cmp -s - $@ 2>/dev/null || echo '$(COMMIT)' > $@
FORCE:

# Emscripten's Node output is CommonJS; keep it so even if a parent folder says "type": "module".
$(WEB_DIR)/package.json:
	@mkdir -p $(@D)
	@echo '{ "type": "commonjs" }' > $@

check-emcc:
	@command -v $(EMCC) >/dev/null 2>&1 || { \
	  echo "emcc not found. Run: source ~/.local/emsdk/emsdk_env.sh (Emscripten $(EMSDK_VERSION), tools/emsdk-version)" >&2; \
	  exit 1; }
	@v=$$($(EMCC) --version | head -n 1 | grep -o '[0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*' | head -n 1); \
	  [ "$$v" = "$(EMSDK_VERSION)" ] || echo "warning: emcc is $$v but tools/emsdk-version pins $(EMSDK_VERSION)" >&2

clean:
	rm -rf $(OBJ_DIR) $(NATIVE_DIR) $(WEB_DIR) $(BENCH_DIR) $(SIZE_REPORT) $(COMMIT_FILE) $(DIST)

# Also forgets the fetched raylib.
distclean:
	rm -rf build $(DIST)

help:
	@echo "Builds: $(or $(BUILDS),(none: no demos/*/demo.mk found))"
	@echo
	@echo "  make native | tests-build | test | web | web-tests-build | test-web"
	@echo "  make serve [PORT=$(PORT)] | smoke | shots-native | bench | bench-web | parity | clean | distclean"
	@echo
	@echo "Per build (<b> is one of the builds above; a demo with variants also works):"
	@echo "  make native-<b> | run-<b> | test-<b> | web-<b> | test-web-<b> | bench-<b>"
	@echo
	@echo "Arguments: IFACE_ARGS='--frames 600'  BENCH_ARGS='--warmup 60 --frames 300 --scene 0'"

# make print-VAR shows a variable, for checking this file.
print-%:
	@echo '$*=$($*)'
