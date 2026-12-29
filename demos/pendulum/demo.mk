# Pendulums (SPEC 10.1): no engine; the RK4 solver is demos/pendulum/pendulum.c.
DEMOS += pendulum
pendulum_ENGINE := none
pendulum_EXTRA_SRC :=
pendulum_CFLAGS :=
# State is about 0.3 MB (2,000 copies and the layer buffers); 16 MB leaves room
# for the stack and the Emscripten runtime.
pendulum_MEMORY_MB := 16
