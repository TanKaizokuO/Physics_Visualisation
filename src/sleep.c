/* Sleeping. Groups of touching or linked bodies ("islands") that have been
 * still for a while are frozen and cost almost nothing until disturbed.
 *
 * The rule that keeps this safe: a sleeping body may rest only on static
 * geometry or on other sleeping bodies, and waking spreads through every contact
 * that carries load. So nothing can be left hanging in the air. */
#include "internal.h"

#include <math.h>
#include <string.h>

#define REST_SPEED 0.05f /* m/s, including the rim speed from spin */
#define REST_STEPS 30
#define SLEEP_PERIOD 10 /* steps between searches for islands */

/* ---- waking ---- */

void pe__flag_wake(PeWorld *w, int slot)
{
    if (!(w->flags[slot] & PE_ASLEEP)) {
        w->restSteps[slot] = 0;
        return;
    }
    w->wakeIsland[w->island[slot]] = 1;
    w->wakePending = true;
}

static bool spread(PeWorld *w, int a, int b)
{
    if (!(w->flags[a] & w->flags[b] & PE_ASLEEP)) return false;
    uint8_t *fa = &w->wakeIsland[w->island[a]], *fb = &w->wakeIsland[w->island[b]];
    if (*fa == *fb) return false;
    *fa = *fb = 1;
    return true;
}

void pe__wake_flagged(PeWorld *w)
{
    if (!w->wakePending) return;
    w->wakePending = false;
    PeContact *parked = w->contact + PE_MAX_CONTACTS - w->parkedCount;

    for (bool changed = true; changed;) {
        changed = false;
        for (int i = 0; i < w->parkedCount; i++)
            if (parked[i].a < PE_MAX_BODIES) changed |= spread(w, parked[i].a, parked[i].b);
        for (int i = 0; i < w->linkSlots; i++) {
            const PeLink *l = &w->link[i];
            if (l->active && l->a < PE_MAX_BODIES) changed |= spread(w, l->a, l->b);
        }
    }
    for (int i = 0; i < w->slotCount; i++) {
        if (!(w->flags[i] & PE_ASLEEP) || !w->wakeIsland[w->island[i]]) continue;
        w->flags[i] &= (uint8_t)~PE_ASLEEP;
        w->restSteps[i] = 0;
        pe__set_mass(w, i);
        w->awakeCount++;
    }
    memset(w->wakeIsland, 0, sizeof w->wakeIsland);
    w->gridStale = true;

    /* Hand the parked impulses back to the cache; close ranks from the back. */
    int kept = 0;
    for (int i = w->parkedCount - 1; i >= 0; i--) {
        PeContact c = parked[i];
        if (w->flags[c.b] & PE_ASLEEP) w->contact[PE_MAX_CONTACTS - ++kept] = c;
        else pe__cache_put(w, pe__key(&c), c.jn, c.jt);
    }
    w->parkedCount = kept;
}

void pe_wake_all(PeWorld *w)
{
    for (int i = 0; i < w->slotCount; i++)
        if (w->flags[i] & PE_ALIVE) pe__flag_wake(w, i);
    pe__wake_flagged(w);
}

/* ---- falling asleep ---- */

static int find_root(PeWorld *w, int i)
{
    while (w->island[i] != i) {
        w->island[i] = w->island[w->island[i]];
        i = w->island[i];
    }
    return i;
}

static void join(PeWorld *w, int a, int b)
{
    if ((w->flags[a] | w->flags[b]) & PE_ASLEEP) return;
    a = find_root(w, a);
    b = find_root(w, b);
    if (a < b) w->island[b] = (uint16_t)a;
    else w->island[a] = (uint16_t)b;
}

static void put_islands_to_sleep(PeWorld *w)
{
    for (int n = 0; n < w->awakeCount; n++) w->island[w->awake[n]] = w->awake[n];
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        if (c->jn > 0 && c->a < PE_MAX_BODIES) join(w, c->a, c->b);
    }
    for (int i = 0; i < w->linkSlots; i++) {
        const PeLink *l = &w->link[i];
        if (l->active && l->a < PE_MAX_BODIES) join(w, l->a, l->b);
    }

    /* wakeIsland doubles as a "someone here is still moving" mark. */
    for (int n = 0; n < w->awakeCount; n++) {
        int i = w->awake[n];
        if (w->restSteps[i] < REST_STEPS) w->wakeIsland[find_root(w, i)] = 1;
    }
    int slept = 0;
    for (int n = 0; n < w->awakeCount; n++) {
        int i = w->awake[n], root = find_root(w, i);
        if (w->wakeIsland[root]) continue;
        PeBody *b = &w->body[i];
        w->island[i] = (uint16_t)root;
        w->flags[i] |= PE_ASLEEP;
        b->vx = b->vy = b->spin = b->invMass = b->invInertia = 0;
        slept++;
    }
    memset(w->wakeIsland, 0, sizeof w->wakeIsland);
    if (slept == 0) return;
    w->awakeCount -= slept;

    /* Park loaded contacts of the new sleepers. Going front to back is safe:
     * live contacts plus parked ones always fit in the array. */
    int live = 0, total = w->contactCount;
    for (int i = 0; i < total;) {
        PeContact c = w->contact[i];
        bool asleep = (w->flags[c.b] & PE_ASLEEP) &&
                      (c.a >= PE_MAX_BODIES || (w->flags[c.a] & PE_ASLEEP));
        if (!asleep) {
            w->contact[live++] = c;
            i++;
        } else if (c.jn > 0) {
            /* Take the last live contact into this gap, then park c in the space
             * that this frees at the back. */
            w->contact[i] = w->contact[--total];
            w->contact[PE_MAX_CONTACTS - ++w->parkedCount] = c;
        } else {
            i++;
        }
    }
    w->contactCount = live;
}

void pe__sleep_update(PeWorld *w)
{
    if (!w->sleeping) return;
    for (int n = 0; n < w->awakeCount; n++) {
        int i = w->awake[n];
        const PeBody *b = &w->body[i];
        float rim = b->spin * b->radius;
        bool still = b->vx * b->vx + b->vy * b->vy + rim * rim < REST_SPEED * REST_SPEED;
        if (!still) w->restSteps[i] = 0;
        else if (w->restSteps[i] < REST_STEPS) w->restSteps[i]++;
    }
    if (w->drag.active) w->restSteps[w->drag.slot] = 0;
    pe__forces_rest(w);

    if (w->stepCount % SLEEP_PERIOD == 0) put_islands_to_sleep(w);
    pe__forces_wake(w);

    /* A sleeping pile that is being leaned on hard has to respond. */
    float h = PE_DT / (float)pe_clampi(w->substeps, 1, 16);
    float g = sqrtf(w->gravityX * w->gravityX + w->gravityY * w->gravityY);
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        if (c->a >= PE_MAX_BODIES) continue;
        bool sa = w->flags[c->a] & PE_ASLEEP, sb = w->flags[c->b] & PE_ASLEEP;
        if (sa == sb) continue;
        /* normalMass is the awake body's mass, as the sleeper's is infinite. */
        if (c->jn > 4 * c->normalMass * g * h) pe__flag_wake(w, sa ? c->a : c->b);
    }
    pe__wake_flagged(w);
}
