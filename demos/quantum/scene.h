/* scene.h: the quantum demo's layout and its scene, parameter, tool, action
 * and metric ids. Shared by demo.c, which builds the scenes, and test.c,
 * which measures them exactly as the page shows them. Positions are in cells
 * of the solver's grid (qm.h): cell (i, j) covers [i, i+1) x [j, j+1).
 */
#ifndef QUANTUM_SCENE_H
#define QUANTUM_SCENE_H

/* Scene ids, in the order of demo_info's "scenes". */
enum { SCENE_TWO_SLITS, SCENE_ONE_SLIT, SCENE_FREE, SCENE_TUNNEL, SCENE_COUNT };

/* Parameter ids, in the order of demo_info's "params". */
enum {
    P_TOOL,
    P_WAVELENGTH, /* de Broglie wavelength of a new packet, cells           */
    P_GAP,        /* slit centres, centre to centre, cells                  */
    P_WIDTH,      /* open cells per slit                                    */
    P_BARRIER,    /* height of every wall, in units of the packet energy E  */
    P_MEASURE,    /* the detection screen records hits                      */
    P_REPEAT,     /* launch again once the packet has gone                  */
    P_PHASE,      /* inside view: draw Re psi (phase and sign) for |psi|^2  */
    P_EDGES,      /* inside view: show the absorbing edges                  */
    P_COUNT
};

/* Tools: values of P_TOOL. */
enum { TOOL_LAUNCH, TOOL_DRAW, TOOL_ERASE, TOOL_COUNT };

/* Actions, in the order of demo_info's "actions". */
enum { A_LAUNCH, A_CLEAR_SCREEN, A_CLEAR_WALLS, A_COUNT };

/* Metrics, in the order of demo_info's "metrics". */
enum {
    M_DETECTIONS,
    M_IN_BOX,      /* probability left in the box, %                       */
    M_THROUGH,     /* probability that crossed the screen line, %          */
    M_EXACT_T,     /* tunnelling scene: the exact transmission, %          */
    M_WAVELENGTH,  /* cells                                                */
    M_ENERGY,      /* k^2 / 2                                              */
    M_WIDTH,       /* rms width of |psi|^2, cells                          */
    M_EXACT_WIDTH, /* free packet: sigma0 sqrt(1 + (t / 2 sigma0^2)^2)     */
    M_TIME,        /* time since the launch, hbar = m = 1, cells           */
    M_PHYSICS,     /* ms                                                   */
    M_STEPS,
    M_COUNT
};

/* Charts, in the order of demo_info's "charts". */
enum { CHART_SCREEN, CHART_WIDTH, CHART_TUNNEL, CHART_COUNT };

/* ---- Grid and time --------------------------------------------------------- */

#define SCENE_N       256  /* grid cells per side                                  */
#define SCENE_EDGE    24   /* absorbing band at every edge, cells (out of view)    */
#define SCENE_ABSORB  1.3  /* absorber strength W0, in units of the packet energy  */
#define SCENE_QDT     0.25 /* solver time step, hbar = m = 1, cells                */
/* Fixed step of the demo: four solver steps per 60 Hz frame, so one unit of
 * solver time per frame. */
#define SCENE_DT      (1.0 / 240.0)
#define SCENE_AXIS_Y  128.0 /* the middle of the grid: slits are symmetric about it */

/* ---- Layout ------------------------------------------------------------------ */

/* The slit barrier: columns 112..115 (4 cells), with soft edges (a smoothstep
 * over one cell either side of each face), so the splitting error stays small
 * and the energy is kept. Waves leave the slits at its right face, x = 116. */
#define SCENE_BARRIER_X   112.0
#define SCENE_BARRIER_T   4.0
#define SCENE_SOFT        1.0
/* The detection screen: the flux through x = 224.5, the centres of column
 * 224, which is 108.5 cells behind the barrier's right face and 7.5 cells in
 * front of the absorbing band. */
#define SCENE_SCREEN_COL  224
/* The tunnelling barrier: a sharp rectangle, columns 140..145 (6 cells, the
 * full height), so the exact formula for a rectangular barrier applies. */
#define SCENE_TUNNEL_X    140.0
#define SCENE_TUNNEL_A    6.0

/* Packets each scene starts with: centre, width along and across the motion,
 * moving in +x. */
#define SLITS_X0      64.0
#define SLITS_ALONG   10.0
#define SLITS_ACROSS  24.0
#define FREE_X0       60.0
#define FREE_SIGMA    6.0
#define TUNNEL_X0     84.0
#define TUNNEL_ALONG  14.0
#define TUNNEL_ACROSS 20.0

/* Parameters each scene sets on purpose when it is loaded after another one
 * (a reset of the same scene keeps what the visitor chose). */
#define SLITS_LAMBDA     8.0
#define SLITS_GAP        48.0
#define SLITS_WIDTH      6.0
#define ONE_SLIT_WIDTH   16.0
#define WALL_HEIGHT      6.0
#define TUNNEL_LAMBDA    16.0
#define TUNNEL_HEIGHT    1.25

/* The test reads the demo's own record of the screen: the time-integrated
 * flux through the screen line per row since the last launch (SCENE_N
 * doubles; the exact distribution of detections), and the open rows of the
 * slits the scene built. Not part of the page interface. */
const double *quantum_screen_flux(void);
void         quantum_slit_layout(int *count, double centre[2], double *width);

#endif /* QUANTUM_SCENE_H */
