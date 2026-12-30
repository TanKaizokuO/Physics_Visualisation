/* pendulum.c: see pendulum.h for the model and conventions.
 *
 * Double pendulum, from the Lagrangian L = T - V with
 *   T = 1/2 (m1+m2) L1^2 w1^2 + 1/2 m2 L2^2 w2^2 + m2 L1 L2 w1 w2 cos(d)
 *   V = -(m1+m2) g L1 cos(th1) - m2 g L2 cos(th2),       d = th1 - th2.
 * The Euler-Lagrange equations are linear in the accelerations:
 *   | (m1+m2) L1^2      m2 L1 L2 cos d | |a1|   | -m2 L1 L2 w2^2 sin d - (m1+m2) g L1 sin th1 |
 *   | m2 L1 L2 cos d    m2 L2^2        | |a2| = |  m2 L1 L2 w1^2 sin d - m2 g L2 sin th2      |
 * The determinant is m2 L1^2 L2^2 (m1 + m2 sin^2 d), which is positive for any
 * positive masses, so the 2x2 solve below never divides by zero. It is formed
 * in that factored way rather than as M11 M22 - M12^2, which would cancel badly
 * when m1 is much lighter than m2.
 *
 * Damping. The demo's slider adds the generalised force Q = -b M w, so after
 * the solve each acceleration simply loses b * w_i. The power it removes is
 * w^T Q = -b w^T M w, and M is positive definite, so damping can only take
 * energy out: it never pumps the motion, whatever the masses and lengths.
 */
#include "pendulum.h"

#include <math.h>

void pend_accel(const PendParams *p, const PendState *s, double *a1, double *a2)
{
    if (p->arms == 1) {
        *a1 = -(p->g / p->l1) * sin(s->th1) - p->damping * s->w1;
        *a2 = 0.0;
        return;
    }

    const double l1 = p->l1, l2 = p->l2, m2 = p->m2, m12 = p->m1 + p->m2, g = p->g;
    const double s1 = sin(s->th1), c1 = cos(s->th1);
    const double s2 = sin(s->th2), c2 = cos(s->th2);
    /* sin and cos of the difference from the four values above: four calls to
     * the maths library per evaluation instead of six. This matters with
     * 2,000 copies times 4 stages times 8 steps per frame. */
    const double sd = s1 * c2 - c1 * s2;
    const double cd = c1 * c2 + s1 * s2;

    const double M11 = m12 * l1 * l1;
    const double M12 = m2 * l1 * l2 * cd;
    const double M22 = m2 * l2 * l2;
    const double f1 = -m2 * l1 * l2 * sd * s->w2 * s->w2 - m12 * g * l1 * s1;
    const double f2 = m2 * l1 * l2 * sd * s->w1 * s->w1 - m2 * g * l2 * s2;
    const double det = m2 * l1 * l1 * l2 * l2 * (p->m1 + m2 * sd * sd);

    *a1 = (M22 * f1 - M12 * f2) / det - p->damping * s->w1;
    *a2 = (M11 * f2 - M12 * f1) / det - p->damping * s->w2;
}

/* Time derivative of the whole state: (w1, w2, a1, a2). */
static void deriv(const PendParams *p, const PendState *s, PendState *d)
{
    d->th1 = s->w1;
    d->th2 = s->w2;
    pend_accel(p, s, &d->w1, &d->w2);
}

/* out = s + h * d */
static void axpy(const PendState *s, double h, const PendState *d, PendState *out)
{
    out->th1 = s->th1 + h * d->th1;
    out->th2 = s->th2 + h * d->th2;
    out->w1 = s->w1 + h * d->w1;
    out->w2 = s->w2 + h * d->w2;
}

void pend_step_rk4(const PendParams *p, PendState *s, double h)
{
    PendState k1, k2, k3, k4, t;
    deriv(p, s, &k1);
    axpy(s, 0.5 * h, &k1, &t);
    deriv(p, &t, &k2);
    axpy(s, 0.5 * h, &k2, &t);
    deriv(p, &t, &k3);
    axpy(s, h, &k3, &t);
    deriv(p, &t, &k4);

    const double h6 = h / 6.0;
    s->th1 += h6 * (k1.th1 + 2.0 * k2.th1 + 2.0 * k3.th1 + k4.th1);
    s->th2 += h6 * (k1.th2 + 2.0 * k2.th2 + 2.0 * k3.th2 + k4.th2);
    s->w1 += h6 * (k1.w1 + 2.0 * k2.w1 + 2.0 * k3.w1 + k4.w1);
    s->w2 += h6 * (k1.w2 + 2.0 * k2.w2 + 2.0 * k3.w2 + k4.w2);
}

double pend_energy(const PendParams *p, const PendState *s)
{
    const double l1 = p->l1, m1 = p->m1, g = p->g;
    if (p->arms == 1)
        return 0.5 * m1 * l1 * l1 * s->w1 * s->w1 - m1 * g * l1 * cos(s->th1);

    const double l2 = p->l2, m2 = p->m2, m12 = m1 + m2;
    const double kinetic = 0.5 * m12 * l1 * l1 * s->w1 * s->w1 + 0.5 * m2 * l2 * l2 * s->w2 * s->w2 +
                           m2 * l1 * l2 * s->w1 * s->w2 * cos(s->th1 - s->th2);
    const double potential = -m12 * g * l1 * cos(s->th1) - m2 * g * l2 * cos(s->th2);
    return kinetic + potential;
}

double pend_energy_scale(const PendParams *p)
{
    if (p->arms == 1) return p->m1 * p->g * p->l1;
    return (p->m1 + p->m2) * p->g * p->l1 + p->m2 * p->g * p->l2;
}

void pend_bobs(const PendParams *p, const PendState *s, double xy[4])
{
    xy[0] = p->l1 * sin(s->th1);
    xy[1] = -p->l1 * cos(s->th1);
    if (p->arms == 1) {
        xy[2] = xy[0];
        xy[3] = xy[1];
        return;
    }
    xy[2] = xy[0] + p->l2 * sin(s->th2);
    xy[3] = xy[1] - p->l2 * cos(s->th2);
}

void pend_bob_motion(const PendParams *p, const PendState *s, double vel[4], double acc[4])
{
    double a1, a2;
    pend_accel(p, s, &a1, &a2);
    /* Bob 1 at L1 (sin th1, -cos th1): velocity L1 w1 (cos th1, sin th1);
     * acceleration L1 a1 (cos th1, sin th1) + L1 w1^2 (-sin th1, cos th1),
     * the tangential and the centripetal part. Bob 2 adds the same terms of
     * its own rod to bob 1's motion. */
    const double c1 = cos(s->th1), s1 = sin(s->th1);
    vel[0] = p->l1 * s->w1 * c1;
    vel[1] = p->l1 * s->w1 * s1;
    acc[0] = p->l1 * (a1 * c1 - s->w1 * s->w1 * s1);
    acc[1] = p->l1 * (a1 * s1 + s->w1 * s->w1 * c1);
    if (p->arms == 1) {
        vel[2] = vel[0];
        vel[3] = vel[1];
        acc[2] = acc[0];
        acc[3] = acc[1];
        return;
    }
    const double c2 = cos(s->th2), s2 = sin(s->th2);
    vel[2] = vel[0] + p->l2 * s->w2 * c2;
    vel[3] = vel[1] + p->l2 * s->w2 * s2;
    acc[2] = acc[0] + p->l2 * (a2 * c2 - s->w2 * s->w2 * s2);
    acc[3] = acc[1] + p->l2 * (a2 * s2 + s->w2 * s->w2 * c2);
}

double pend_period_exact(const PendParams *p, double amplitude)
{
    const double pi = 3.14159265358979323846;
    amplitude = fabs(amplitude);
    if (!(amplitude < pi)) return 0.0;
    /* K(k) = pi / (2 AGM(1, sqrt(1 - k^2))); about 5 rounds reach double
     * precision, and the cap only guards against a value that never settles. */
    const double k = sin(0.5 * amplitude);
    double a = 1.0, b = sqrt(1.0 - k * k);
    for (int i = 0; i < 32 && fabs(a - b) > 1e-15 * a; i++) {
        const double an = 0.5 * (a + b);
        b = sqrt(a * b);
        a = an;
    }
    const double kk = pi / (a + b);
    return 4.0 * sqrt(p->l1 / p->g) * kk;
}
