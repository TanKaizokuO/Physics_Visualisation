/* World setup, bodies, materials, segments and the step itself. */
#include "internal.h"

#include <math.h>
#include <string.h>
#include <time.h>

static double now_ms(void)
{
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6;
}

bool pe_init(PeWorld *w, float width, float height)
{
    memset(w, 0, sizeof *w);
    if (!(width > 0 && height > 0)) return false;
    w->width = width;
    w->height = height;
    if (!pe__grid_init(w)) return false;
    w->gravityY = w->lastGravityY = -9.81f;
    w->angularDamping = 0.5f;
    w->hitSpeed = 1.0f;
    w->substeps = 4;
    w->sleeping = true;
    w->gridStale = true;
    w->materials[0] = (PeMaterial){.friction = 0.5f, .restitution = 0.2f, .density = 1.0f};
    w->materialCount = 1;
    return true;
}

/* ---- bodies ---- */

PeBodyDef pe_body_def(float x, float y, float radius)
{
    return (PeBodyDef){.x = x, .y = y, .radius = radius, .category = 1, .mask = 0xFFFF};
}

int pe__slot(const PeWorld *w, PeId id)
{
    uint32_t slot = id & 0xFFFF;
    if (id == 0 || slot >= (uint32_t)w->slotCount) return -1;
    if (!(w->flags[slot] & PE_ALIVE) || w->gen[slot] != id >> 16) return -1;
    return (int)slot;
}

PeId pe_id_at(const PeWorld *w, int slot)
{
    if (slot < 0 || slot >= w->slotCount || !(w->flags[slot] & PE_ALIVE)) return 0;
    return ((uint32_t)w->gen[slot] << 16) | (uint32_t)slot;
}

static float slot_mass(const PeWorld *w, int slot)
{
    float r = w->body[slot].radius;
    return w->materials[w->material[slot]].density * PE_PI * r * r;
}

void pe__set_mass(PeWorld *w, int slot)
{
    PeBody *b = &w->body[slot];
    b->invMass = 1.0f / slot_mass(w, slot);
    b->invInertia = 2.0f * b->invMass / (b->radius * b->radius); /* solid disc */
}

PeId pe_spawn(PeWorld *w, const PeBodyDef *def)
{
    int slot;
    if (w->freeCount > 0) slot = w->freeSlot[--w->freeCount];
    else if (w->slotCount < PE_MAX_BODIES) slot = w->slotCount++;
    else return 0;

    PeBody *b = &w->body[slot];
    *b = (PeBody){.x = def->x, .y = def->y, .vx = def->vx, .vy = def->vy, .spin = def->spin};
    b->radius = pe_maxf(PE_MIN_RADIUS, pe_minf(def->radius, PE_MAX_RADIUS));
    w->material[slot] = def->material < w->materialCount ? def->material : 0;
    w->category[slot] = def->category;
    w->mask[slot] = def->mask;
    w->angle[slot] = 0;
    w->restSteps[slot] = 0;
    w->flags[slot] = PE_ALIVE | PE_FRESH;
    if (w->gen[slot] == 0) w->gen[slot] = 1;
    pe__set_mass(w, slot);
    w->bodyCount++;
    w->awakeCount++;
    w->gridStale = true;
    return pe_id_at(w, slot);
}

bool pe_destroy(PeWorld *w, PeId id)
{
    int slot = pe__slot(w, id);
    if (slot < 0) return false;
    pe__forces_destroy(w, slot);
    /* Anything resting on this body has to notice that it is gone. */
    pe__flag_wake(w, slot);
    pe__wake_flagged(w);
    for (int i = 0; i < w->linkSlots; i++) {
        PeLink *l = &w->link[i];
        if (l->active && (l->a == slot || l->b == slot)) l->active = false;
    }
    if (w->drag.active && w->drag.slot == slot) w->drag.active = false;
    w->flags[slot] = 0;
    w->gen[slot] = (uint16_t)(w->gen[slot] == 0xFFFF ? 1 : w->gen[slot] + 1);
    w->freeSlot[w->freeCount++] = (uint16_t)slot;
    w->bodyCount--;
    w->awakeCount--;
    w->gridStale = true;
    return true;
}

const PeBody *pe_get(const PeWorld *w, PeId id)
{
    int slot = pe__slot(w, id);
    return slot < 0 ? NULL : &w->body[slot];
}

float pe_mass(const PeWorld *w, PeId id)
{
    int slot = pe__slot(w, id);
    return slot < 0 ? 0.0f : slot_mass(w, slot);
}

bool pe_is_asleep(const PeWorld *w, PeId id)
{
    int slot = pe__slot(w, id);
    return slot >= 0 && (w->flags[slot] & PE_ASLEEP);
}

void pe_set_velocity(PeWorld *w, PeId id, float vx, float vy)
{
    int slot = pe__slot(w, id);
    if (slot < 0) return;
    pe__flag_wake(w, slot);
    pe__wake_flagged(w);
    w->body[slot].vx = vx;
    w->body[slot].vy = vy;
    w->gridStale = true;
}

void pe_apply_impulse(PeWorld *w, PeId id, float jx, float jy)
{
    int slot = pe__slot(w, id);
    if (slot < 0) return;
    pe__flag_wake(w, slot);
    pe__wake_flagged(w);
    PeBody *b = &w->body[slot];
    b->vx += jx * b->invMass;
    b->vy += jy * b->invMass;
    w->gridStale = true;
}

/* ---- materials and segments ---- */

int pe_add_material(PeWorld *w, PeMaterial m)
{
    if (w->materialCount == PE_MAX_MATERIALS || !(m.density > 0)) return -1;
    w->materials[w->materialCount] = m;
    return w->materialCount++;
}

int pe_add_segment(PeWorld *w, float ax, float ay, float bx, float by, uint8_t material)
{
    if (ax == bx && ay == by) return -1;
    int i = 0;
    while (i < w->segmentCount && w->segment[i].active) i++;
    if (i == PE_MAX_SEGMENTS) return -1;
    if (i == w->segmentCount) w->segmentCount++;
    w->segment[i] = (PeSegment){ax, ay, bx, by, true};
    w->belt[i] = 0;
    w->material[PE_FIRST_SEGMENT + i] = material < w->materialCount ? material : 0;
    pe_wake_all(w);
    return i;
}

void pe_remove_segment(PeWorld *w, int index)
{
    if (index < 0 || index >= w->segmentCount || !w->segment[index].active) return;
    w->segment[index].active = false;
    pe_wake_all(w);
}

/* ---- step ---- */

static void collect_awake(PeWorld *w)
{
    int n = 0;
    for (int i = 0; i < w->slotCount; i++)
        if ((w->flags[i] & (PE_ALIVE | PE_ASLEEP)) == PE_ALIVE) w->awake[n++] = (uint16_t)i;
    w->awakeCount = n;
}

void pe_step(PeWorld *w)
{
    double t0 = now_ms();
    w->stepCount++;
    w->hitCount = 0;
    w->stats = (PeStats){.sleepingContacts = w->parkedCount};
    bool tilted = w->gravityX != w->lastGravityX || w->gravityY != w->lastGravityY;
    w->lastGravityX = w->gravityX;
    w->lastGravityY = w->gravityY;
    if ((tilted || !w->sleeping) && w->awakeCount < w->bodyCount) pe_wake_all(w);
    if (w->awakeCount == 0) return;

    collect_awake(w);
    pe__grid_build(w);
    double t1 = now_ms();

    /* Band mode threads pair finding as well, so it keeps the workers until the solve
     * is done. Otherwise the solve takes them for itself. */
    bool hold = w->bands > 0;
    if (hold) pe__threads_begin(w);
    pe__find_contacts(w);
    if (w->wakePending) {
        /* Something is about to hit a sleeping pile: wake it first, so that the
         * whole pile takes the impact, then look for contacts again. */
        pe__wake_flagged(w);
        collect_awake(w);
        pe__grid_build(w);
        pe__find_contacts(w);
    }
    double t2 = now_ms();

    pe__solve(w);
    if (hold) pe__threads_end(w);
    double t3 = now_ms();

    pe__cache_store(w);
    for (int i = 0; i < w->awakeCount; i++) w->flags[w->awake[i]] &= (uint8_t)~PE_FRESH;
    w->stats.awake = w->awakeCount;
    w->stats.contacts = w->contactCount;
    pe__sleep_update(w);
    w->gridStale = true;
    double t4 = now_ms();

    w->stats.sleepingContacts = w->parkedCount;
    w->stats.gridMs = (float)(t1 - t0);
    w->stats.contactMs = (float)(t2 - t1);
    w->stats.solveMs = (float)(t3 - t2);
    w->stats.sleepMs = (float)(t4 - t3);
    w->stats.totalMs = (float)(t4 - t0);
}

/* ---- diagnostics ---- */

uint64_t pe_hash(const PeWorld *w)
{
    uint64_t h = 1469598103934665603u;
    for (int i = 0; i < w->slotCount; i++) {
        if (!(w->flags[i] & PE_ALIVE)) continue;
        const PeBody *b = &w->body[i];
        float v[6] = {b->x, b->y, b->vx, b->vy, b->spin, w->angle[i]};
        uint32_t u[6];
        memcpy(u, v, sizeof u);
        for (int k = 0; k < 6; k++) h = (h ^ u[k]) * 1099511628211u;
    }
    return h;
}

double pe_energy(const PeWorld *w)
{
    double e = 0;
    for (int i = 0; i < w->slotCount; i++) {
        if (!(w->flags[i] & PE_ALIVE)) continue;
        const PeBody *b = &w->body[i];
        double m = slot_mass(w, i), inertia = 0.5 * m * b->radius * b->radius;
        e += 0.5 * m * ((double)b->vx * b->vx + (double)b->vy * b->vy);
        e += 0.5 * inertia * b->spin * b->spin;
        e -= m * ((double)w->gravityX * b->x + (double)w->gravityY * b->y);
    }
    return e;
}
