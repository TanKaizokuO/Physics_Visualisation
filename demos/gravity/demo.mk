# Gravity: 2D Barnes-Hut N-body. No engine; the physics is demos/gravity/nbody.c
# and the scenes are demos/gravity/scenes.c.
DEMOS += gravity
gravity_ENGINE := none
gravity_EXTRA_SRC :=
gravity_CFLAGS :=
# State is about 6 MB at the 16,384-star maximum (bodies, the quadtree's node
# pool, layer buffers); 32 MB leaves room for the stack and the runtime.
gravity_MEMORY_MB := 32
