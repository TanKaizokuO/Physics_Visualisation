/* Tools, gravity and materials. Nothing here reads the mouse or keyboard, so selftest.c and
 * the web adapter (demos/circles) can drive it. */
#include "pe_demo.h"

#include <math.h>

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* sqrtf rather than hypotf: C libraries may round hypotf differently, and ropes and walls
 * laid in the browser must land exactly where the native build puts them. */
static float len2d(float x, float y) { return sqrtf(x * x + y * y); }

void controls_scene(Controls *c, const PeWorld *w)
{
    c->held = false;
    c->gravSize = c->sceneGravity = -w->gravityY;
    c->gravAngle = 0;
    c->bounce = c->friction = 0;
    for (int i = 0; i < PE_MAX_MATERIALS; i++) c->base[i] = w->materials[i];
}

/* ---- tools ---- */

void snap_point(const PeWorld *w, float *x, float *y)
{
    float px = clampf(*x, 0, w->width), py = clampf(*y, 0, w->height);
    if (px < SNAP) px = 0;
    if (px > w->width - SNAP) px = w->width;
    if (py < SNAP) py = 0;
    if (py > w->height - SNAP) py = w->height;
    float best = SNAP;
    *x = px;
    *y = py;
    for (int i = 0; i < w->segmentCount; i++) {
        const PeSegment *s = &w->segment[i];
        if (!s->active) continue;
        for (int end = 0; end < 2; end++) {
            float ex = end ? s->bx : s->ax, ey = end ? s->by : s->ay;
            float d = len2d(ex - px, ey - py);
            if (d < best) {
                best = d;
                *x = ex;
                *y = ey;
            }
        }
    }
}

int rope_plan(const PeWorld *w, float x0, float y0, float x1, float y1, float *xs, float *ys)
{
    x0 = clampf(x0, ROPE_RADIUS, w->width - ROPE_RADIUS);
    x1 = clampf(x1, ROPE_RADIUS, w->width - ROPE_RADIUS);
    y0 = clampf(y0, ROPE_RADIUS, w->height - ROPE_RADIUS);
    y1 = clampf(y1, ROPE_RADIUS, w->height - ROPE_RADIUS);
    float len = len2d(x1 - x0, y1 - y0);
    int n = (int)(len / ROPE_STEP + 0.001f);
    if (n < MIN_ROPE) return 0;
    if (n > MAX_ROPE) n = MAX_ROPE;
    for (int i = 0; i < n; i++) { /* the first circle is one link from the start */
        xs[i] = x0 + (x1 - x0) / len * ROPE_STEP * (float)(i + 1);
        ys[i] = y0 + (y1 - y0) / len * ROPE_STEP * (float)(i + 1);
    }
    return n;
}

static void lay_rope(PeWorld *w, float x0, float y0, float x1, float y1, bool loose)
{
    float xs[MAX_ROPE], ys[MAX_ROPE];
    int n = rope_plan(w, x0, y0, x1, y1, xs, ys);
    PeId prev = 0;
    for (int i = 0; i < n; i++) {
        PeBodyDef d = pe_body_def(xs[i], ys[i], ROPE_RADIUS);
        PeId b = pe_spawn(w, &d);
        if (!b) return;
        PeLinkDef l = {.a = prev, .b = b, .length = ROPE_STEP,
                       .anchorX = clampf(x0, ROPE_RADIUS, w->width - ROPE_RADIUS),
                       .anchorY = clampf(y0, ROPE_RADIUS, w->height - ROPE_RADIUS)};
        if ((prev || !loose) && !pe_add_link(w, &l)) { /* out of links */
            pe_destroy(w, b);
            return;
        }
        prev = b;
    }
}

float segment_distance(const PeSegment *s, float x, float y)
{
    float ex = s->bx - s->ax, ey = s->by - s->ay;
    float u = clampf(((x - s->ax) * ex + (y - s->ay) * ey) / (ex * ex + ey * ey), 0, 1);
    return len2d(x - s->ax - ex * u, y - s->ay - ey * u);
}

PeId pick_near(PeWorld *w, float x, float y, float reach)
{
    PeId id = pe_pick(w, x, y);
    if (id || !(reach > 0)) return id;
    /* Nothing under the point: the circle whose edge is nearest, within reach. Ties go to
     * the first found, and the query's order is fixed, so the choice repeats. */
    PeId found[64];
    int n = pe_query_circle(w, x, y, reach, found, 64);
    float best = INFINITY;
    for (int i = 0; i < n; i++) {
        const PeBody *b = pe_get(w, found[i]);
        if (!b) continue;
        float gap = len2d(b->x - x, b->y - y) - b->radius;
        if (gap < best) {
            best = gap;
            id = found[i];
        }
    }
    return id;
}

static void erase_at(PeWorld *w, float x, float y)
{
    for (int i = 0; i < w->segmentCount; i++)
        if (w->segment[i].active && segment_distance(&w->segment[i], x, y) < ERASE_RADIUS)
            pe_remove_segment(w, i);
    PeId found[64];
    int n;
    do {
        n = pe_query_circle(w, x, y, ERASE_RADIUS, found, 64);
        for (int i = 0; i < n; i++) pe_destroy(w, found[i]);
    } while (n == 64);
}

void tool_select(Controls *c, PeWorld *w, Tool tool)
{
    if (c->held && c->tool == TOOL_HAND) pe_drag_end(w);
    c->held = false;
    c->tool = tool;
}

void tool_press(Controls *c, PeWorld *w, float x, float y)
{
    if (x < 0 || x > w->width || y < 0 || y > w->height) return;
    c->held = true;
    c->x0 = c->x = x;
    c->y0 = c->y = y;
    if (c->tool == TOOL_HAND) {
        PeId id = pick_near(w, x, y, c->pickRadius);
        if (id) pe_drag_begin(w, id, x, y);
    } else if (c->tool == TOOL_ERASE) {
        erase_at(w, x, y);
    }
}

void tool_move(Controls *c, PeWorld *w, float x, float y)
{
    if (!c->held) return;
    if (c->tool == TOOL_HAND && w->drag.active) {
        pe_drag_move(w, x, y);
    } else if (c->tool == TOOL_ERASE) {
        /* Cover the whole stroke, however fast the mouse moved. */
        float dx = x - c->x, dy = y - c->y;
        int steps = (int)(len2d(dx, dy) / ERASE_RADIUS) + 1;
        for (int i = 1; i <= steps; i++)
            erase_at(w, c->x + dx * (float)i / (float)steps, c->y + dy * (float)i / (float)steps);
    }
    c->x = x;
    c->y = y;
}

void tool_release(Controls *c, PeWorld *w, bool loose)
{
    if (!c->held) return;
    c->held = false;
    if (c->tool == TOOL_HAND) {
        pe_drag_end(w);
    } else if (c->tool == TOOL_WALL) {
        float ax = c->x0, ay = c->y0, bx = c->x, by = c->y;
        snap_point(w, &ax, &ay);
        snap_point(w, &bx, &by);
        /* Test the drag itself too: snapping must not turn a click into a wall. */
        if (len2d(c->x - c->x0, c->y - c->y0) >= MIN_WALL && len2d(bx - ax, by - ay) >= MIN_WALL)
            pe_add_segment(w, ax, ay, bx, by, 0);
    } else if (c->tool == TOOL_ROPE) {
        lay_rope(w, c->x0, c->y0, c->x, c->y, loose);
    }
}

/* ---- gravity and materials ---- */

static void apply_gravity(const Controls *c, PeWorld *w)
{
    w->gravityX = c->gravSize * sinf(c->gravAngle);
    w->gravityY = -c->gravSize * cosf(c->gravAngle);
}

void gravity_change(Controls *c, PeWorld *w, float dAngle, float dSize)
{
    c->gravAngle = remainderf(c->gravAngle + dAngle, 6.2831853f);
    c->gravSize = clampf(c->gravSize + dSize, 0, 30);
    apply_gravity(c, w);
}

void gravity_set(Controls *c, PeWorld *w, float size, float angle)
{
    c->gravAngle = remainderf(angle, 6.2831853f);
    c->gravSize = clampf(size, 0, 30);
    apply_gravity(c, w);
}

void gravity_reset(Controls *c, PeWorld *w)
{
    c->gravAngle = 0;
    c->gravSize = c->sceneGravity;
    apply_gravity(c, w);
}

static void apply_materials(const Controls *c, PeWorld *w)
{
    for (int i = 0; i < w->materialCount; i++) {
        w->materials[i].restitution = clampf(c->base[i].restitution + c->bounce, 0, 1);
        w->materials[i].friction = clampf(c->base[i].friction + c->friction, 0, 2);
    }
    pe_wake_all(w);
}

void material_change(Controls *c, PeWorld *w, float dBounce, float dFriction)
{
    c->bounce = clampf(c->bounce + dBounce, -1, 1);
    c->friction = clampf(c->friction + dFriction, -1, 1);
    apply_materials(c, w);
}

void material_set(Controls *c, PeWorld *w, float bounce, float friction)
{
    /* Wider than material_change's steps allow, so that friction can reach 2 from any base. */
    c->bounce = clampf(bounce, -1, 1);
    c->friction = clampf(friction, -2, 2);
    apply_materials(c, w);
}

void material_reset(Controls *c, PeWorld *w)
{
    c->bounce = c->friction = 0;
    apply_materials(c, w);
}
