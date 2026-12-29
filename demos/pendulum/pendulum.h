/* pendulum.h: equations of motion of a single and a double pendulum, and one
 * classical fourth-order Runge-Kutta step. Physics only: nothing here knows
 * about the demo interface, so demo.c (the adapter) and test.c (the checks)
 * run exactly the same code.
 *
 * Model (SPEC 10.1): point bobs on rigid, massless rods that hang from a fixed
 * pivot at the origin. Each angle is measured from straight down, positive
 * counter-clockwise, so with y up a bob sits at (L sin(theta), -L cos(theta))
 * relative to the point it hangs from. Every quantity is a double: the energy
 * check asks for drift below 1e-4 of a fixed scale over 57,600 steps, and the
 * many-copies scene starts copies about 1e-8 rad apart.
 */
#ifndef PENDULUM_H
#define PENDULUM_H

typedef struct PendParams {
    double l1, l2;  /* rod lengths, m                                         */
    double m1, m2;  /* bob masses, kg                                         */
    double g;       /* gravity, m/s^2                                         */
    double damping; /* b, 1/s; every angular acceleration loses b * omega     */
    int    arms;    /* 1: single pendulum (l2, m2 unused), 2: double pendulum */
} PendParams;

typedef struct PendState {
    double th1, th2; /* angles from straight down, rad (th2 unused for 1 arm) */
    double w1, w2;   /* angular speeds, rad/s                                 */
} PendState;

/* Angular accelerations for state `s`. */
void pend_accel(const PendParams *p, const PendState *s, double *a1, double *a2);

/* Advance `s` by one classical RK4 step of `h` seconds. */
void pend_step_rk4(const PendParams *p, PendState *s, double h);

/* Total mechanical energy, J, with the potential measured from the pivot. */
double pend_energy(const PendParams *p, const PendState *s);

/* The fixed energy scale that drift is divided by: (m1+m2) g L1 + m2 g L2 for
 * two arms, m1 g L1 for one. The total energy itself can be near zero (a
 * double pendulum released from about 100 degrees has E close to 0), so a
 * percentage of it would be meaningless (SPEC 10.1). */
double pend_energy_scale(const PendParams *p);

/* Bob positions relative to the pivot: xy = {x1, y1, x2, y2}, metres, y up.
 * For one arm, x2 and y2 repeat bob 1. */
void pend_bobs(const PendParams *p, const PendState *s, double xy[4]);

#endif /* PENDULUM_H */
