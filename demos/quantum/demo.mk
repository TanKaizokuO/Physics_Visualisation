# Quantum slits: no engine; the split-step Fourier solver is demos/quantum/qm.c.
DEMOS += quantum
quantum_ENGINE := none
quantum_EXTRA_SRC :=
# -O3 for the FFT's inner loops in the native build too (the web build already
# uses -O3); about 30% faster per step than -O2. Never -ffast-math.
quantum_CFLAGS := -O3
# State is about 7 MB: the wave function, two scratch grids, the kinetic and
# potential tables (complex doubles, 1 MB each), the potential, the wall and
# display grids and the screen's 4,000 dots. 16 MB leaves room for the stack
# and the Emscripten runtime.
quantum_MEMORY_MB := 16
