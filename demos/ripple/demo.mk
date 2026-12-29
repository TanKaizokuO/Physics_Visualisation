# Ripple tank (SPEC 10.2): no engine; the wave solver is demos/ripple/ripple.c.
DEMOS += ripple
ripple_ENGINE := none
ripple_EXTRA_SRC :=
ripple_CFLAGS :=
# State is three 512 x 288 float grids (1.7 MB) plus small tables; 16 MB leaves
# room for the stack and the Emscripten runtime.
ripple_MEMORY_MB := 16
