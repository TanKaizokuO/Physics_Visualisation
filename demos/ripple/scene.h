/* scene.h: the ripple tank's scene layout, parameter and scene ids. Shared by
 * demo.c, which builds the scenes, and test.c, which measures the two-slit
 * scene exactly as the page shows it. Positions are cell indices (ripple.h).
 */
#ifndef RIPPLE_SCENE_H
#define RIPPLE_SCENE_H

/* Scene ids, in the order of demo_info's "scenes". Two slits is first because
 * a page that opens a demo without naming a scene loads scene 0. */
enum {
    SCENE_TWO_SLITS,
    SCENE_OPEN,
    SCENE_ONE_SLIT,
    SCENE_TWO_SOURCES,
    SCENE_MIRROR,
    SCENE_COUNT
};

/* Parameter ids, in the order of demo_info's "params". The last two are
 * "Inside view" overlays. */
enum { P_TOOL, P_WAVELENGTH, P_GAP, P_WIDTH, P_DAMPING, P_SOURCES, P_SHOW_PATHS, P_SHOW_BANDS, P_COUNT };

/* Tools: values of P_TOOL. */
enum { TOOL_DROP, TOOL_DRAW, TOOL_ERASE, TOOL_COUNT };

/* Metrics, in the order of demo_info's "metrics". */
enum { M_FREQUENCY, M_PHYSICS, M_STEPS, M_BAND_MEASURED, M_BAND_EXACT, M_COUNT };

/* Layout. The plane-wave source sits 16 cells inside the hidden left band;
 * the slit barrier leaves L = 256 cells to the screen line of the two-slit
 * check (barrier middle at 192.5, screen at 448.5) and 39 cells more to the
 * band. */
#define SCENE_CENTRE_Y   144 /* the tank's middle row: slits are symmetric about it */
#define SCENE_SOURCE_X   40  /* column driven by the plane-wave source               */
#define SCENE_BARRIER_X  192 /* first column of the slit barrier                     */
#define SCENE_BARRIER_T  2   /* barrier thickness, cells                             */
#define SCENE_SOURCES_X  256 /* column of the two point sources                      */
#define SCENE_SCREEN_L   256 /* the band chart's line: this many cells behind the
                              * middle of the barrier (x = 448.5, the test's line)   */

/* The fixed step: six per 60 Hz frame (SPEC 10.2). */
#define SCENE_DT (1.0 / 360.0)

#endif /* RIPPLE_SCENE_H */
