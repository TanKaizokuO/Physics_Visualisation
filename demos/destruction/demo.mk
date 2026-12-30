# Destruction (SPEC 10.5, small version): bonded circles on the circle engine.
DEMOS += destruction
destruction_ENGINE := circles
destruction_EXTRA_SRC :=
destruction_CFLAGS :=
# Fixed WebAssembly memory in MB (MEM-1). PeWorld alone is 16,350,848 bytes (15.6 MiB);
# the demo adds 974,336 bytes, under 1 MB (per-slot blending arrays, bond table, frame and
# contact-overlay buffers, chart traces, the strip's tables; measured natively with size(1)).
destruction_MEMORY_MB := 32
