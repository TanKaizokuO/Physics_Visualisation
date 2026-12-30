/* nbody.h: 2D gravitational N-body physics for the gravity demo.
 *
 * Bodies move in a plane under Newton's inverse-square attraction with
 * Plummer softening: the pull of body j on body i is
 *
 *     F = G m_i m_j r / (r^2 + eps^2)^(3/2),     r = x_j - x_i,
 *
 * which is minus the gradient of the pair potential -G m_i m_j / sqrt(r^2 + eps^2).
 * Units are N-body units: G = 1 throughout, lengths and masses are whatever
 * the scene says (demos/gravity/scenes.c).
 *
 * Forces come from a Barnes-Hut quadtree. A cell of side s whose centre of
 * mass is a distance d from the body, and whose centre of mass is delta away
 * from its geometric centre, is used as one point mass when
 *
 *     d > s / theta + delta,
 *
 * the "bmax" form of the opening rule, which can never accept a cell that
 * holds the body itself for theta < sqrt(2). An accepted cell acts through
 * its mass and its quadrupole (the softened potential expanded to second
 * order about the cell's centre of mass), so the force error falls as
 * theta^3 rather than theta^2. Leaves hold up to NB_LEAF_MAX bodies and are
 * summed directly when opened; theta = 0 opens every cell, so the sum is
 * exact. The tree's nodes come from one static pool (no allocation, MEM-2).
 *
 * A few bodies may be marked heavy (galaxy cores, suns, dropped masses). They
 * stay out of the tree: every pair that involves a heavy body is summed
 * directly with its own softening eps_heavy, so a heavy body acts like a
 * small Plummer sphere (a galaxy's bulge) rather than a point, and stars that
 * pass through it do not need tiny steps. Pairs are still symmetric, so
 * momentum and the energy below are conserved as before.
 *
 * Time stepping is the kick-drift-kick leapfrog with a fixed step h: second
 * order, symplectic and time-reversible, one force evaluation per step.
 *
 * Physics only: nothing here knows about the demo interface or drawing. */
#ifndef NBODY_H
#define NBODY_H

#include <stdint.h>

#define NB_MAX       16640 /* bodies                                          */
#ifndef NB_LEAF_MAX
#define NB_LEAF_MAX  8     /* bodies in one leaf of the quadtree              */
#endif
#define NB_MAX_DEPTH 48    /* deeper cells become leaves, however full       */
#define NB_NODE_CAP  (2 * NB_MAX + 256)
#define NB_THETA_MAX 1.2   /* the opening rule is safe below sqrt(2)          */
#define NB_MAX_HEAVY 64    /* heavy bodies; flags past this many are ignored   */

/* One cell of the quadtree, stored in depth-first order: an internal cell's
 * first child is the next node, and `skip` is the node after its subtree. */
typedef struct NbNode {
    double  cx, cy;       /* centre of mass                                  */
    double  m;            /* total mass                                      */
    double  ropen2;       /* used as one mass when d^2 >= ropen2             */
    double  ixx, ixy, iyy; /* second moments sum m s s^T about the centre of mass */
    int32_t skip;         /* next node when this subtree is not opened       */
    int32_t first, count; /* its bodies, as positions in tree order          */
    int32_t leaf;         /* 1: no children, sum the bodies directly         */
    float   bx, by, half; /* the square: centre and half its side (drawing)  */
    int32_t depth;
} NbNode;

/* Bodies as parallel arrays the caller owns (static storage). */
typedef struct NbSystem {
    int     n;
    double *x, *y;   /* positions                                            */
    double *vx, *vy; /* velocities                                           */
    double *ax, *ay; /* accelerations, filled by nb_accel                    */
    double *m;       /* masses, all > 0                                      */
    double *phi;     /* potential at each body from all others (no attractor) */
    double  eps;     /* Plummer softening length, >= 0                       */
    double  theta;   /* opening angle, 0..NB_THETA_MAX; 0 = exact            */
    uint8_t *heavy;  /* 1 marks a heavy body; NULL: none                     */
    double  eps_heavy; /* softening of every pair with a heavy body, >= 0    */

    /* Optional external attractor: a softened point mass at a fixed place,
     * pulling every body (the demo's attractor tool). Not part of phi. */
    int    attract;
    double attract_x, attract_y, attract_m, attract_eps;

    /* Filled by nb_accel: force terms summed (cells plus bodies) and nodes. */
    long interactions;
    int  nodes;
} NbSystem;

/* Accelerations and potentials of every body from the quadtree (and the
 * attractor, if on). Builds the tree from the current positions. */
void nb_accel(NbSystem *s);

/* The same by direct summation over all pairs, O(N^2), into the given arrays
 * (which may be s->ax ...), with the same softening rule for heavy bodies.
 * The reference for the tests. No attractor. */
void nb_accel_direct(const NbSystem *s, double *ax, double *ay, double *phi);

/* One kick-drift-kick step of length h. s->ax, s->ay must hold the
 * accelerations at the current positions (call nb_accel once after setting
 * up or changing the bodies); on return they hold them at the new positions,
 * and velocities are synchronised with positions. */
void nb_step(NbSystem *s, double h);

/* Diagnostics. G = 1. */
double nb_kinetic(const NbSystem *s);
double nb_potential(const NbSystem *s);        /* 1/2 sum m phi, from nb_accel  */
double nb_potential_direct(const NbSystem *s); /* exact pair sum, O(N^2)        */
void   nb_momentum(const NbSystem *s, double *px, double *py);
double nb_angular_momentum(const NbSystem *s); /* z component about the origin  */
void   nb_center_of_mass(const NbSystem *s, double *cx, double *cy, double *vx, double *vy);

/* The tree from the last nb_accel, for drawing. Valid until the next call. */
const NbNode *nb_tree(int *count);

#endif /* NBODY_H */
