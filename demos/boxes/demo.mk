# Boxes (SPEC 10.5, full version): no engine; the rigid-body engine for boxes
# and the pieces cut from them is demos/boxes/rb.c, written for this demo.
DEMOS += boxes
boxes_ENGINE := none
boxes_EXTRA_SRC :=
boxes_CFLAGS :=
# State is about 4.3 MB: the world (two contact lists of 4,096 pairs, 512
# bodies, 1,024 joints) and the layer buffers. 16 MB leaves room for the stack
# and the Emscripten runtime.
boxes_MEMORY_MB := 16
