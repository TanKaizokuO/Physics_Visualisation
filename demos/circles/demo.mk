# Circles: the engine in engines/circles behind shared/demo.h. See README.md.
DEMOS += circles
circles_ENGINE := circles
# The native demo's own scenes, tools and colour data, so web and native run the same code.
# None of these files uses raylib (main.c and view.c do, and are never listed here).
circles_EXTRA_SRC := engines/circles/demo/scenes.c engines/circles/demo/controls.c \
  engines/circles/demo/track.c
# Nothing extra: the strict flags already have -ffp-contract=off, which the hash check needs.
circles_CFLAGS :=
# Static state is 17.4 MiB in WebAssembly: PeWorld (16,350,848 bytes), the frame buffers
# (1.1 MiB) and track.c's blending and pressure arrays (0.75 MiB). 32 MB leaves room for the
# stack, the C runtime and engine growth.
circles_MEMORY_MB := 32
