# The water demo: the SPH engine in engines/fluid, at three quality levels.
# Comments stay on their own lines (a comment after a value leaves spaces in it).
DEMOS += water
water_ENGINE := fluid
water_EXTRA_SRC :=
water_CFLAGS :=
# One build of everything per level (SPEC 8.2, WAT-1). The flag reaches the
# engine, the demo and test.c alike, so all three agree on the spacing.
water_VARIANTS := low medium high
water_VARIANT_FLAGS_low := -DFLUID_LEVEL=0
water_VARIANT_FLAGS_medium := -DFLUID_LEVEL=1
water_VARIANT_FLAGS_high := -DFLUID_LEVEL=2
# Static state: 3.8 MB at High (2.75 MB simulation, 1.1 MB frame buffers), 2.3 MB
# at Medium, 1.2 MB at Low. 32 MB leaves ample room for the stack and the runtime.
water_MEMORY_MB := 32
