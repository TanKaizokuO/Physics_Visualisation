# Optics: exact 2D ray tracing through glass (SPEC 10.4). No engine; the
# tracer is demos/optics/optics.c. State is about 6.8 MB of static arrays
# (65,536 traced segments in double precision plus their packed floats),
# so 16 MB holds it with room for the 256 KB stack and the test's buffers.
DEMOS += optics
optics_ENGINE    := none
optics_EXTRA_SRC :=
optics_CFLAGS    :=
optics_MEMORY_MB := 16
