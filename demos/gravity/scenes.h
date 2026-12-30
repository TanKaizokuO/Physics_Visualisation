/* scenes.h: starting conditions of the gravity demo's scenes, shared by the
 * adapter (demo.c) and the physics tests (test.c), so the tests check exactly
 * what the demo shows. N-body units: G = 1. */
#ifndef GRAV_SCENES_H
#define GRAV_SCENES_H

#include <stdint.h>

#include "nbody.h"

enum { GS_GALAXIES, GS_PLUMMER, GS_SOLAR, GS_FIGURE8, GS_COUNT };

/* Body kinds, for drawing. */
enum { GK_STAR = 0, GK_HEAVY = 1, GK_PLANET = 2, GK_SUN = 3 };

/* Star counts: the default was chosen by measurement so that one frame of
 * physics stays well inside 8 ms natively (README.md). */
#define GRAV_STARS_DEFAULT 6144
#define GRAV_STARS_MIN     256
#define GRAV_STARS_MAX     16384
#define GRAV_THETA_DEFAULT 0.7

/* The figure-eight orbit of three equal masses (Chenciner and Montgomery
 * 2000), with the initial conditions and period computed by Simo:
 * x1 = -x2 = (0.97000436, -0.24308753), x3 = 0, v3 = -2 v1 = -2 v2 =
 * (-0.93240737, -0.86473146), period 6.32591398, for G = m = 1. */
#define GRAV_FIGURE8_PERIOD 6.32591398

typedef struct GravScene {
    double eps;        /* Plummer softening the scene starts with            */
    double eps_heavy;  /* softening of pairs with a heavy body (core, sun)   */
    double time_scale; /* model time units per real second at speed 1        */
    int    substeps;   /* leapfrog steps per 1/60 s of real time             */
    double view[4];    /* x0, y0, x1, y1                                     */
    double vcolor;     /* star speed drawn white                             */
    double star_radius;
} GravScene;

extern const GravScene grav_scene[GS_COUNT];

/* Each builder fills s->n, x, y, vx, vy and m, s->heavy when it is not NULL
 * (galaxy cores and the Sun are heavy), and kind[], colour[] and planet[]
 * when not NULL (the drawing kind, a material-palette value and a planet
 * number or -1). It uses s->eps, s->eps_heavy and s->theta wherever it needs
 * forces to set up an equilibrium. On return s->ax, s->ay and s->phi hold the
 * accelerations of the returned state (nb_accel), the centre of mass is at
 * rest at the origin, and the return value is the number of bodies. */
int grav_build_galaxies(NbSystem *s, int stars, uint32_t seed, uint8_t *kind, float *colour, int8_t *planet);
int grav_build_plummer(NbSystem *s, int stars, uint32_t seed, uint8_t *kind, float *colour, int8_t *planet);
int grav_build_solar(NbSystem *s, uint32_t seed, uint8_t *kind, float *colour, int8_t *planet);
int grav_build_figure8(NbSystem *s, uint8_t *kind, float *colour, int8_t *planet);

/* Two bodies of masses m1 and m2 on a Kepler orbit of semi-major axis a and
 * eccentricity e, starting at pericentre on the x axis (tests only). */
int grav_build_two_body(NbSystem *s, double m1, double m2, double a, double e);

/* Planets of the solar-system scene: GRAV_PLANETS bodies after the Sun. */
#define GRAV_PLANETS 7

/* Plummer scale radius (the half-mass radius in projection) and mass. */
#define GRAV_PLUMMER_A 0.8
#define GRAV_PLUMMER_M 1.0

#endif /* GRAV_SCENES_H */
