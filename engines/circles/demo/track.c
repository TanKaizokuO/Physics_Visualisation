/* The state drawing needs besides the world: last step's positions, so motion can be
 * drawn between steps, and each circle's pressure. No raylib here, so the native window
 * (view.c) and the web adapter (demos/circles) colour and blend circles the same way. */
#include "pe_demo.h"

#include <string.h>

#define MIN_SCALE 5.0f /* newtons; lowest top of the pressure scale */

static PeId prevId[PE_MAX_BODIES];
static float prevX[PE_MAX_BODIES], prevY[PE_MAX_BODIES], prevAngle[PE_MAX_BODIES];
static float pressure[PE_MAX_BODIES];
static PeId pressureId[PE_MAX_BODIES];
static float pressureScale = MIN_SCALE;

void track_reset(void)
{
    /* A new scene reuses the same handles, so they all have to be forgotten. */
    memset(prevId, 0, sizeof prevId);
    memset(pressureId, 0, sizeof pressureId);
    memset(pressure, 0, sizeof pressure);
    pressureScale = MIN_SCALE;
}

void track_before_step(const PeWorld *w)
{
    for (int i = 0; i < w->slotCount; i++) {
        prevId[i] = pe_id_at(w, i);
        prevX[i] = w->body[i].x;
        prevY[i] = w->body[i].y;
        prevAngle[i] = w->angle[i];
    }
}

void track_position(const PeWorld *w, int slot, float alpha, float *x, float *y, float *angle)
{
    *x = w->body[slot].x;
    *y = w->body[slot].y;
    *angle = w->angle[slot];
    /* A circle that was not here before the last step (new, or a reused slot) has
     * nothing to blend from. */
    if (prevId[slot] == 0 || prevId[slot] != pe_id_at(w, slot)) return;
    *x = prevX[slot] + (*x - prevX[slot]) * alpha;
    *y = prevY[slot] + (*y - prevY[slot]) * alpha;
    *angle = prevAngle[slot] + (*angle - prevAngle[slot]) * alpha;
}

void track_after_step(const PeWorld *w)
{
    /* Sleepers have no live contacts, so they keep the value they had. */
    for (int i = 0; i < w->slotCount; i++) {
        PeId id = pe_id_at(w, i);
        if (pressureId[i] != id || !pe_is_asleep(w, id)) pressure[i] = 0;
        pressureId[i] = id;
    }
    /* jn is the impulse of one substep */
    int substeps = w->substeps < 1 ? 1 : w->substeps > 16 ? 16 : w->substeps;
    float perSecond = (float)substeps / PE_DT;
    for (int i = 0; i < w->contactCount; i++) {
        const PeContact *c = &w->contact[i];
        if (c->a < PE_MAX_BODIES && !pe_is_asleep(w, pe_id_at(w, c->a))) pressure[c->a] += c->jn * perSecond;
        if (!pe_is_asleep(w, pe_id_at(w, c->b))) pressure[c->b] += c->jn * perSecond;
    }
    float top = MIN_SCALE;
    for (int i = 0; i < w->slotCount; i++)
        if (pressure[i] > top) top = pressure[i];
    pressureScale += (top - pressureScale) * 0.05f;
}

float track_pressure(int slot)
{
    return slot >= 0 && slot < PE_MAX_BODIES ? pressure[slot] : 0.0f;
}

float track_pressure_scale(void)
{
    return pressureScale;
}
