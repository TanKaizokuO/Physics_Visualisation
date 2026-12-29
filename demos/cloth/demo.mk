# Tearing cloth (SPEC 10.3). The solver is cloth.c in this folder (XPBD), so no engine.
DEMOS += cloth
cloth_ENGINE := none
cloth_EXTRA_SRC :=
cloth_CFLAGS :=
# Fixed WebAssembly memory in MB (MEM-1). The state is under 1 MB: the Cloth struct
# (about 0.3 MB), the frame buffers and, in the test build, a second Cloth.
cloth_MEMORY_MB := 8
