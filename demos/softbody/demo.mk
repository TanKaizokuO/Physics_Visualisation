# Soft bodies: pressure blobs (rings of circles on springs, filled with an ideal gas)
# on the circle engine.
DEMOS += softbody
softbody_ENGINE := circles
softbody_EXTRA_SRC :=
softbody_CFLAGS :=
# Fixed WebAssembly memory in MB (MEM-1). PeWorld alone is about 15.6 MiB; the demo adds
# about 0.3 MB (the blob tables, two 64 KB slot maps, chart traces and frame buffers).
softbody_MEMORY_MB := 32
