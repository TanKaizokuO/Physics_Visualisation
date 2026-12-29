/* Extra forces on awake bodies: attractors, wind and fluid zones, motors and
 * conveyor belts. Each costs nothing while none of its kind exists. */
#include "internal.h"

#include <math.h>
#include <string.h>

/* m/s^2. A weaker push is ignored when deciding what sleeps or wakes; a free
 * body under a stronger one would pass the rest speed before falling asleep. */
#define FORCE_REST 0.05f
#define SOURCE_STEP 0.25f /* how far an attached source moves before waking again */

/* acosf() as musl computes it, from FreeBSD's e_acosf.c, under this notice:
 *
 * ====================================================
 * Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
 *
 * Developed at SunPro, a Sun Microsystems, Inc. business.
 * Permission to use, copy, modify, and distribute this
 * software is freely granted, provided that this notice
 * is preserved.
 * ====================================================
 *
 * The engine carries its own copy so that every build computes the same bits: glibc's
 * acosf and the web build's (musl) may round differently, which would break the
 * native-against-web hash check. It uses only basic arithmetic and sqrtf, which are
 * exact in IEEE arithmetic everywhere. Replacing libm's acosf changed the hashes of
 * scenes with fluid zones once. */
static float acos_ratio(float z)
{
    const float pS0 = 1.6666586697e-01f, pS1 = -4.2743422091e-02f, pS2 = -8.6563630030e-03f,
                qS1 = -7.0662963390e-01f;
    float p = z * (pS0 + z * (pS1 + z * pS2));
    float q = 1.0f + z * qS1;
    return p / q;
}

static float portable_acosf(float x)
{
    const float pio2_hi = 1.5707962513e+00f, pio2_lo = 7.5497894159e-08f;
    uint32_t hx, ix;
    memcpy(&hx, &x, sizeof hx);
    ix = hx & 0x7fffffff;
    if (ix >= 0x3f800000) { /* |x| >= 1, or NaN */
        if (ix == 0x3f800000) return hx >> 31 ? 2 * pio2_hi + 0x1p-120f : 0;
        return (x - x) / (x - x);
    }
    if (ix < 0x3f000000) { /* |x| < 0.5 */
        if (ix <= 0x32800000) return pio2_hi + 0x1p-120f; /* |x| < 2^-26 */
        return pio2_hi - (x - (pio2_lo - x * acos_ratio(x * x)));
    }
    if (hx >> 31) { /* x < -0.5 */
        float z = (1 + x) * 0.5f, s = sqrtf(z), t = acos_ratio(z) * s - pio2_lo;
        return 2 * (pio2_hi - (s + t));
    }
    /* x > 0.5 */
    float z = (1 - x) * 0.5f, s = sqrtf(z), df;
    uint32_t hs;
    memcpy(&hs, &s, sizeof hs);
    hs &= 0xfffff000;
    memcpy(&df, &hs, sizeof df);
    float c = (z - df * df) / (s + df);
    float t = acos_ratio(z) * s + c;
    return 2 * (df + t);
}

/* Share of the circle's area below the surface at height `top`. */
static float submerged(const PeBody *b, float top)
{
    float d = (b->y - top) / b->radius; /* centre above the surface, in radii */
    if (d <= -1) return 1;
    if (d >= 1) return 0;
    return (portable_acosf(d) - d * sqrtf(1 - d * d)) / PE_PI;
}

static bool in_zone(const PeZone *z, const PeBody *b)
{
    if (b->x < z->x0 || b->x > z->x1 || b->y < z->y0) return false;
    return z->kind == PE_ZONE_WIND ? b->y <= z->y1 : b->y - b->radius < z->y1;
}

/* Where an attractor is now; slot is the body carrying it, or -1. */
static bool source(const PeWorld *w, int i, float *x, float *y, int *slot)
{
    const PeAttractor *a = &w->attractor[i];
    if (!w->attractorOn[i]) return false;
    *slot = -1;
    *x = a->x;
    *y = a->y;
    if (a->body == 0) return true;
    *slot = pe__slot(w, a->body);
    if (*slot < 0) return false;
    *x = w->body[*slot].x;
    *y = w->body[*slot].y;
    return true;
}

/* Acceleration of a body at (x,y) towards a source at (sx,sy). */
static void pull_at(const PeAttractor *a, float sx, float sy, float x, float y, float *ax,
                    float *ay)
{
    float dx = sx - x, dy = sy - y;
    float d2 = dx * dx + dy * dy + a->softening * a->softening;
    float k = a->strength / (d2 * sqrtf(d2));
    *ax = dx * k;
    *ay = dy * k;
}

/* ---- per substep ---- */

static void attract(PeWorld *w, float h)
{
    for (int i = 0; i < w->attractorSlots; i++) {
        float sx, sy, rx = 0, ry = 0;
        int slot;
        if (!source(w, i, &sx, &sy, &slot)) continue;
        for (int n = 0; n < w->awakeCount; n++) {
            int k = w->awake[n];
            if (k == slot) continue;
            PeBody *b = &w->body[k];
            float ax, ay;
            pull_at(&w->attractor[i], sx, sy, b->x, b->y, &ax, &ay);
            b->vx += ax * h;
            b->vy += ay * h;
            if (slot >= 0) {
                rx -= ax / b->invMass;
                ry -= ay / b->invMass;
            }
        }
        if (slot < 0) continue;
        float im = 1 / pe_mass(w, w->attractor[i].body);
        w->pull[i].ax = rx * im;
        w->pull[i].ay = ry * im;
        if (w->flags[slot] & PE_ASLEEP) continue;
        w->body[slot].vx += rx * im * h;
        w->body[slot].vy += ry * im * h;
    }
    /* The solver capped the speed before this; keep the cap true. */
    for (int n = 0; n < w->awakeCount; n++) {
        PeBody *b = &w->body[w->awake[n]];
        float v2 = b->vx * b->vx + b->vy * b->vy;
        if (v2 > PE_MAX_SPEED * PE_MAX_SPEED) {
            float f = PE_MAX_SPEED / sqrtf(v2);
            b->vx *= f;
            b->vy *= f;
        }
    }
}

static void apply_zones(PeWorld *w, float h)
{
    for (int n = 0; n < w->awakeCount; n++) {
        PeBody *b = &w->body[w->awake[n]];
        for (int i = 0; i < w->zoneSlots; i++) {
            const PeZone *z = &w->zone[i];
            if (!w->zoneOn[i] || !in_zone(z, b)) continue;
            float c = z->drag * h;
            if (z->kind == PE_ZONE_FLUID) {
                float f = submerged(b, z->y1);
                /* weight of the displaced fluid, against gravity */
                float lift = z->density * f * PE_PI * b->radius * b->radius * b->invMass * h;
                b->vx -= w->gravityX * lift;
                b->vy -= w->gravityY * lift;
                c *= f;
                b->spin /= 1 + c;
            }
            /* implicit, so any drag is stable */
            b->vx = (b->vx + c * z->vx) / (1 + c);
            b->vy = (b->vy + c * z->vy) / (1 + c);
        }
    }
}

static void run_motors(PeWorld *w, float h)
{
    for (int i = 0; i < w->motorCount; i++) {
        const PeMotor *m = &w->motor[i];
        int slot = pe__slot(w, m->body);
        if (slot < 0 || (w->flags[slot] & PE_ASLEEP)) continue;
        PeBody *b = &w->body[slot];
        float most = m->maxTorque * b->invInertia * h;
        b->spin += pe_maxf(-most, pe_minf(m->spin - b->spin, most));
    }
}

void pe__apply_forces(PeWorld *w, float h)
{
    if (w->attractorSlots) attract(w, h);
    if (w->zoneSlots) apply_zones(w, h);
    if (w->motorCount) run_motors(w, h);
}

float pe__belt_surface(const PeWorld *w, int segment, float nx, float ny)
{
    float speed = w->belt[segment];
    if (speed == 0) return 0;
    const PeSegment *s = &w->segment[segment];
    float ex = s->bx - s->ax, ey = s->by - s->ay;
    return speed * (ey * nx - ex * ny) / sqrtf(ex * ex + ey * ey);
}

/* ---- sleeping ---- */

/* The push on a body that contacts have to resist if it is to stay still: wind,
 * attractors, and in a fluid whatever weight is not carried by buoyancy. */
static void push_on(const PeWorld *w, int k, float *px, float *py)
{
    const PeBody *b = &w->body[k];
    float x = 0, y = 0, lift = 0;
    bool wet = false;
    for (int i = 0; i < w->zoneSlots; i++) {
        const PeZone *z = &w->zone[i];
        if (!w->zoneOn[i] || !in_zone(z, b)) continue;
        float f = 1;
        if (z->kind == PE_ZONE_FLUID) {
            f = submerged(b, z->y1);
            lift += z->density * f * PE_PI * b->radius * b->radius * b->invMass;
            wet = true;
        }
        x += z->drag * f * z->vx;
        y += z->drag * f * z->vy;
    }
    if (wet) {
        x += w->gravityX * (1 - lift);
        y += w->gravityY * (1 - lift);
    }
    for (int i = 0; i < w->attractorSlots; i++) {
        float sx, sy, ax, ay;
        int slot;
        if (!source(w, i, &sx, &sy, &slot) || slot == k) continue;
        pull_at(&w->attractor[i], sx, sy, b->x, b->y, &ax, &ay);
        x += ax;
        y += ay;
    }
    *px = x;
    *py = y;
}

/* Is the contact force (dx,dy) on body k against its push? */
static void mark_blocked(PeWorld *w, int k, float dx, float dy)
{
    float x = w->pushX[k], y = w->pushY[k], along = dx * x + dy * y;
    if (along < 0 && 16 * along * along > x * x + y * y) w->flags[k] |= PE_BLOCKED;
}

void pe__forces_rest(PeWorld *w)
{
    for (int i = 0; i < w->motorCount; i++) {
        int slot = pe__slot(w, w->motor[i].body);
        if (slot >= 0 && w->motor[i].spin != 0) w->restSteps[slot] = 0;
    }
    /* Only belts give a contact a surface speed. */
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        if (c->surface != 0 && c->total > 0) w->restSteps[c->b] = 0;
    }
    if (!w->attractorSlots && !w->zoneSlots) return;

    for (int n = 0; n < w->awakeCount; n++) {
        int k = w->awake[n];
        push_on(w, k, &w->pushX[k], &w->pushY[k]);
    }
    for (int i = 0; i < w->attractorSlots; i++) {
        float sx, sy;
        int slot;
        if (!source(w, i, &sx, &sy, &slot) || slot < 0 || (w->flags[slot] & PE_ASLEEP)) continue;
        w->pushX[slot] += w->pull[i].ax;
        w->pushY[slot] += w->pull[i].ay;
    }
    /* A body is held if something it touches pushes back. Whatever holds it has
     * to be held too, or the whole island stays awake. */
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        if (c->total <= 0) continue;
        if (!(w->flags[c->b] & PE_ASLEEP)) mark_blocked(w, c->b, c->nx, c->ny);
        if (c->a < PE_MAX_BODIES && !(w->flags[c->a] & PE_ASLEEP))
            mark_blocked(w, c->a, -c->nx, -c->ny);
    }
    for (int n = 0; n < w->awakeCount; n++) {
        int k = w->awake[n];
        float x = w->pushX[k], y = w->pushY[k];
        if (!(w->flags[k] & PE_BLOCKED) && x * x + y * y > FORCE_REST * FORCE_REST)
            w->restSteps[k] = 0;
        w->flags[k] &= (uint8_t)~PE_BLOCKED;
    }
}

/* Flags the sleepers an attractor at (x,y) would pull noticeably. */
static void wake_near(PeWorld *w, float x, float y, float strength)
{
    float reach2 = fabsf(strength) / FORCE_REST;
    for (int i = 0; i < w->slotCount; i++) {
        if (!(w->flags[i] & PE_ASLEEP)) continue;
        float dx = w->body[i].x - x, dy = w->body[i].y - y;
        if (dx * dx + dy * dy < reach2) pe__flag_wake(w, i);
    }
}

void pe__forces_wake(PeWorld *w)
{
    for (int i = 0; i < w->attractorSlots; i++) {
        float sx, sy;
        int slot;
        if (!source(w, i, &sx, &sy, &slot) || slot < 0) continue;
        float ax = w->pull[i].ax, ay = w->pull[i].ay;
        if ((w->flags[slot] & PE_ASLEEP) && ax * ax + ay * ay > 4 * FORCE_REST * FORCE_REST)
            pe__flag_wake(w, slot);
        float dx = sx - w->pull[i].x, dy = sy - w->pull[i].y;
        if (dx * dx + dy * dy < SOURCE_STEP * SOURCE_STEP) continue;
        wake_near(w, w->pull[i].x, w->pull[i].y, w->attractor[i].strength);
        wake_near(w, sx, sy, w->attractor[i].strength);
        w->pull[i].x = sx;
        w->pull[i].y = sy;
    }
}

/* ---- attractors ---- */

static bool attractor_valid(const PeWorld *w, const PeAttractor *a)
{
    return isfinite(a->x) && isfinite(a->y) && isfinite(a->strength) && isfinite(a->softening) &&
           (a->body == 0 || pe__slot(w, a->body) >= 0);
}

static bool attractor_live(const PeWorld *w, int i)
{
    return i >= 0 && i < w->attractorSlots && w->attractorOn[i];
}

/* Wake what the attractor in slot i pulls, and the body that carries it. */
static void touch_attractor(PeWorld *w, int i)
{
    float sx, sy;
    int slot;
    if (!source(w, i, &sx, &sy, &slot)) return;
    if (slot >= 0) pe__flag_wake(w, slot);
    wake_near(w, sx, sy, w->attractor[i].strength);
    w->pull[i].x = sx;
    w->pull[i].y = sy;
}

static void place_attractor(PeWorld *w, int i, const PeAttractor *a)
{
    w->attractor[i] = *a;
    w->attractor[i].softening = pe_maxf(a->softening, PE_MIN_RADIUS);
    w->attractorOn[i] = true;
    w->pull[i].ax = w->pull[i].ay = 0;
    touch_attractor(w, i);
}

static void drop_attractor(PeWorld *w, int i)
{
    touch_attractor(w, i);
    w->attractorOn[i] = false;
    while (w->attractorSlots > 0 && !w->attractorOn[w->attractorSlots - 1]) w->attractorSlots--;
}

int pe_add_attractor(PeWorld *w, const PeAttractor *a)
{
    int i = 0;
    while (i < w->attractorSlots && w->attractorOn[i]) i++;
    if (i == PE_MAX_ATTRACTORS || !attractor_valid(w, a)) return -1;
    if (i == w->attractorSlots) w->attractorSlots++;
    place_attractor(w, i, a);
    pe__wake_flagged(w);
    return i;
}

bool pe_set_attractor(PeWorld *w, int index, const PeAttractor *a)
{
    if (!attractor_live(w, index) || !attractor_valid(w, a)) return false;
    touch_attractor(w, index); /* what it used to pull */
    place_attractor(w, index, a);
    pe__wake_flagged(w);
    return true;
}

bool pe_remove_attractor(PeWorld *w, int index)
{
    if (!attractor_live(w, index)) return false;
    drop_attractor(w, index);
    pe__wake_flagged(w);
    return true;
}

/* ---- zones ---- */

static bool zone_valid(const PeZone *z)
{
    return z->x1 > z->x0 && z->y1 > z->y0 && isfinite(z->vx) && isfinite(z->vy) &&
           z->drag >= 0 && isfinite(z->drag) && z->density >= 0 && isfinite(z->density);
}

static bool zone_live(const PeWorld *w, int i)
{
    return i >= 0 && i < w->zoneSlots && w->zoneOn[i];
}

static void wake_zone(PeWorld *w, const PeZone *z)
{
    float e = PE_MAX_RADIUS;
    for (int i = 0; i < w->slotCount; i++) {
        if (!(w->flags[i] & PE_ASLEEP)) continue;
        const PeBody *b = &w->body[i];
        if (b->x >= z->x0 - e && b->x <= z->x1 + e && b->y >= z->y0 - e && b->y <= z->y1 + e)
            pe__flag_wake(w, i);
    }
}

int pe_add_zone(PeWorld *w, const PeZone *z)
{
    int i = 0;
    while (i < w->zoneSlots && w->zoneOn[i]) i++;
    if (i == PE_MAX_ZONES || !zone_valid(z)) return -1;
    if (i == w->zoneSlots) w->zoneSlots++;
    w->zone[i] = *z;
    w->zoneOn[i] = true;
    wake_zone(w, z);
    pe__wake_flagged(w);
    return i;
}

bool pe_set_zone(PeWorld *w, int index, const PeZone *z)
{
    if (!zone_live(w, index) || !zone_valid(z)) return false;
    wake_zone(w, &w->zone[index]);
    w->zone[index] = *z;
    wake_zone(w, z);
    pe__wake_flagged(w);
    return true;
}

bool pe_remove_zone(PeWorld *w, int index)
{
    if (!zone_live(w, index)) return false;
    wake_zone(w, &w->zone[index]);
    pe__wake_flagged(w);
    w->zoneOn[index] = false;
    while (w->zoneSlots > 0 && !w->zoneOn[w->zoneSlots - 1]) w->zoneSlots--;
    return true;
}

/* ---- motors and belts ---- */

static int find_motor(const PeWorld *w, PeId body)
{
    int i = 0;
    while (i < w->motorCount && w->motor[i].body != body) i++;
    return i;
}

bool pe_set_motor(PeWorld *w, PeId body, float spin, float maxTorque)
{
    int slot = pe__slot(w, body);
    if (slot < 0 || !isfinite(spin) || !isfinite(maxTorque)) return false;
    int i = find_motor(w, body);
    if (maxTorque > 0) {
        if (i == PE_MAX_MOTORS) return false;
        if (i == w->motorCount) w->motorCount++;
        w->motor[i] = (PeMotor){body, spin, maxTorque};
    } else if (i < w->motorCount) {
        w->motor[i] = w->motor[--w->motorCount];
    }
    pe__flag_wake(w, slot);
    pe__wake_flagged(w);
    return true;
}

bool pe_set_belt(PeWorld *w, int segment, float speed)
{
    if (segment < 0 || segment >= w->segmentCount || !w->segment[segment].active ||
        !isfinite(speed))
        return false;
    if (w->belt[segment] == speed) return true;
    w->belt[segment] = speed;
    /* Sleepers resting on it are in the parked contacts. */
    const PeContact *parked = w->contact + PE_MAX_CONTACTS - w->parkedCount;
    for (int i = 0; i < w->parkedCount; i++)
        if (parked[i].a == PE_FIRST_SEGMENT + segment) pe__flag_wake(w, parked[i].b);
    pe__wake_flagged(w);
    return true;
}

void pe__forces_destroy(PeWorld *w, int slot)
{
    PeId id = pe_id_at(w, slot);
    for (int i = 0; i < w->attractorSlots; i++)
        if (w->attractorOn[i] && w->attractor[i].body == id) drop_attractor(w, i);
    int i = find_motor(w, id);
    if (i < w->motorCount) w->motor[i] = w->motor[--w->motorCount];
}
