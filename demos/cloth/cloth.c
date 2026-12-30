/* cloth.c: the XPBD cloth solver described in cloth.h. */
#include "cloth.h"

#include <math.h>
#include <string.h>

#define CLOTH_PI 3.14159265f

#define DISC_RESTITUTION 0.3f  /* bounce off the box walls                         */
#define BOUNCE_MIN_SPEED 0.5f  /* m/s: slower impacts do not bounce, so discs settle */
#define DISC_FRICTION    0.3f  /* sliding friction of a disc on the floor            */
#define FLOOR_FRICTION   0.5f  /* share of a node's sliding the floor removes per substep */
#define DISC_MIN_RADIUS  0.05f
#define DISC_MAX_RADIUS  2.0f

enum { HIT_FLOOR = 1, HIT_CEILING = 2, HIT_LEFT = 4, HIT_RIGHT = 8 };

/* ---- Setup -------------------------------------------------------------------- */

void cloth_reset(Cloth *c, float width, float height)
{
    memset(c, 0, sizeof *c);
    c->gravity = 9.81f;
    c->wind = 0.0f;
    c->drag = CLOTH_DRAG;
    c->substeps = CLOTH_SUBSTEPS;
    c->width = width;
    c->height = height;
    c->grab = -1;
    c->grabMaxSpeed = 12.0f;
}

int cloth_add_node(Cloth *c, float x, float y, float mass)
{
    if (c->nodeCount >= CLOTH_MAX_NODES || !isfinite(x) || !isfinite(y)) return -1;
    int i = c->nodeCount++;
    c->x[i] = c->px[i] = c->lastX[i] = x;
    c->y[i] = c->py[i] = c->lastY[i] = y;
    c->vx[i] = c->vy[i] = 0.0f;
    c->fx[i] = c->fy[i] = 0.0f;
    c->invMass[i] = mass > 0.0f ? 1.0f / mass : 0.0f;
    c->pinned[i] = mass > 0.0f ? 0 : 1;
    return i;
}

void cloth_pin(Cloth *c, int node)
{
    if (node < 0 || node >= c->nodeCount) return;
    c->pinned[node] = 1;
    c->vx[node] = c->vy[node] = 0.0f;
    if (node == c->grab) c->grabSavedInvMass = 0.0f; /* held: stays kinematic until let go */
    else c->invMass[node] = 0.0f;
}

int cloth_add_link(Cloth *c, int a, int b, int kind, float rest, float compliance, float breakForce)
{
    if (c->linkCount >= CLOTH_MAX_LINKS) return -1;
    if (a < 0 || b < 0 || a >= c->nodeCount || b >= c->nodeCount || a == b) return -1;
    int i = c->linkCount++;
    ClothLink *l = &c->link[i];
    memset(l, 0, sizeof *l);
    l->a = (uint16_t)a;
    l->b = (uint16_t)b;
    l->kind = (uint8_t)kind;
    l->alive = 1;
    for (int k = 0; k < 4; k++) l->dep[k] = -1;
    if (!(rest > 0.0f)) rest = (float)hypot(c->x[b] - c->x[a], c->y[b] - c->y[a]);
    l->rest = rest;
    l->compliance = compliance > 0.0f ? compliance : 0.0f;
    l->breakForce = breakForce > 0.0f ? breakForce : 0.0f;
    if (kind == CLOTH_THREAD) c->threadsAlive++;
    return i;
}

void cloth_link_deps(Cloth *c, int link, int a0, int a1, int b0, int b1)
{
    if (link < 0 || link >= c->linkCount) return;
    int16_t *d = c->link[link].dep;
    d[0] = (int16_t)a0;
    d[1] = (int16_t)a1;
    d[2] = (int16_t)b0;
    d[3] = (int16_t)b1;
}

int cloth_add_tri(Cloth *c, int n0, int n1, int n2, int l0, int l1, int l2)
{
    if (c->triCount >= CLOTH_MAX_TRIS || l0 < 0 || l1 < 0 || l2 < 0) return -1;
    int t = c->triCount++;
    ClothTri *tr = &c->tri[t];
    tr->node[0] = (uint16_t)n0;
    tr->node[1] = (uint16_t)n1;
    tr->node[2] = (uint16_t)n2;
    tr->link[0] = (uint16_t)l0;
    tr->link[1] = (uint16_t)l1;
    tr->link[2] = (uint16_t)l2;
    return t;
}

int cloth_tri_alive(const Cloth *c, int t)
{
    const ClothTri *tr = &c->tri[t];
    return c->link[tr->link[0]].alive && c->link[tr->link[1]].alive && c->link[tr->link[2]].alive;
}

int cloth_build_sheet(Cloth *c, const ClothSheet *s)
{
    /* Link indices of the threads, by node: hIdx joins (i,j)-(i+1,j), vIdx
     * joins (i,j)-(i,j+1). Static, so a large sheet costs no stack. */
    static int hIdx[CLOTH_MAX_NODES], vIdx[CLOTH_MAX_NODES];

    const int nx = s->nx, ny = s->ny;
    if (nx < 1 || ny < 1 || nx * ny < 2) return -1;
    const int shear = s->shearCompliance > 0.0f && nx > 1 && ny > 1;
    const int bend = s->bendCompliance > 0.0f;
    const int tris = s->tris && shear;
    const int nodes = nx * ny;
    const int threads = (nx - 1) * ny + nx * (ny - 1);
    const int cells = (nx - 1) * (ny - 1);
    const int bends = bend ? (nx > 2 ? (nx - 2) * ny : 0) + (ny > 2 ? nx * (ny - 2) : 0) : 0;
    if (c->nodeCount + nodes > CLOTH_MAX_NODES) return -1;
    if (c->linkCount + threads + (shear ? 2 * cells : 0) + bends > CLOTH_MAX_LINKS) return -1;
    if (tris && c->triCount + 2 * cells > CLOTH_MAX_TRIS) return -1;

    const int first = c->nodeCount;
#define NODE(i, j) (first + (j) * nx + (i))
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++)
            cloth_add_node(c, s->x0 + (float)i * s->dx, s->yTop - (float)j * s->dy, CLOTH_NODE_MASS);

    for (int j = 0; j < ny; j++)
        for (int i = 0; i + 1 < nx; i++)
            hIdx[j * nx + i] = cloth_add_link(c, NODE(i, j), NODE(i + 1, j), CLOTH_THREAD, CLOTH_SPACING,
                                              CLOTH_THREAD_COMPLIANCE, s->breakForce);
    for (int j = 0; j + 1 < ny; j++)
        for (int i = 0; i < nx; i++)
            vIdx[j * nx + i] = cloth_add_link(c, NODE(i, j), NODE(i, j + 1), CLOTH_THREAD, CLOTH_SPACING,
                                              CLOTH_THREAD_COMPLIANCE, s->breakForce);

    if (shear) {
        for (int j = 0; j + 1 < ny; j++) {
            for (int i = 0; i + 1 < nx; i++) {
                /* a b    the cell's corners; its threads are top a-b, bottom c-d,
                 * c d    left a-c and right b-d */
                const int a = NODE(i, j), b = NODE(i + 1, j), cc = NODE(i, j + 1), d = NODE(i + 1, j + 1);
                const int top = hIdx[j * nx + i], bottom = hIdx[(j + 1) * nx + i];
                const int left = vIdx[j * nx + i], right = vIdx[j * nx + i + 1];
                const int ad = cloth_add_link(c, a, d, CLOTH_SHEAR, 0.0f, s->shearCompliance, 0.0f);
                const int bc = cloth_add_link(c, b, cc, CLOTH_SHEAR, 0.0f, s->shearCompliance, 0.0f);
                cloth_link_deps(c, ad, top, right, left, bottom); /* a-b-d or a-c-d */
                cloth_link_deps(c, bc, top, left, right, bottom); /* b-a-c or b-d-c */
                if (!tris) continue;
                /* Alternate the diagonal that splits the cell, so the fill has
                 * no direction of its own. */
                if (((i + j) & 1) == 0) {
                    cloth_add_tri(c, a, b, d, top, right, ad);
                    cloth_add_tri(c, a, d, cc, ad, bottom, left);
                } else {
                    cloth_add_tri(c, a, b, cc, top, bc, left);
                    cloth_add_tri(c, b, d, cc, right, bottom, bc);
                }
            }
        }
    }

    if (bend) {
        for (int j = 0; j < ny; j++)
            for (int i = 0; i + 2 < nx; i++) {
                int l = cloth_add_link(c, NODE(i, j), NODE(i + 2, j), CLOTH_BEND, 0.0f, s->bendCompliance, 0.0f);
                cloth_link_deps(c, l, hIdx[j * nx + i], hIdx[j * nx + i + 1], -1, -1);
            }
        for (int j = 0; j + 2 < ny; j++)
            for (int i = 0; i < nx; i++) {
                int l = cloth_add_link(c, NODE(i, j), NODE(i, j + 2), CLOTH_BEND, 0.0f, s->bendCompliance, 0.0f);
                cloth_link_deps(c, l, vIdx[j * nx + i], vIdx[(j + 1) * nx + i], -1, -1);
            }
    }
#undef NODE
    return first;
}

int cloth_add_disc(Cloth *c, float x, float y, float vx, float vy, float r)
{
    if (!isfinite(x) || !isfinite(y) || !isfinite(vx) || !isfinite(vy) || !isfinite(r)) return -1;
    int slot = -1;
    for (int k = 0; k < CLOTH_MAX_DISCS; k++)
        if (!c->disc[k].alive) {
            slot = k;
            break;
        }
    if (slot < 0) { /* all used: replace the oldest */
        slot = 0;
        for (int k = 1; k < CLOTH_MAX_DISCS; k++)
            if (c->disc[k].born < c->disc[slot].born) slot = k;
    }
    r = r < DISC_MIN_RADIUS ? DISC_MIN_RADIUS : r > DISC_MAX_RADIUS ? DISC_MAX_RADIUS : r;
    ClothDisc *d = &c->disc[slot];
    memset(d, 0, sizeof *d);
    d->x = d->px = d->lastX = x;
    d->y = d->py = d->lastY = y;
    d->vx = vx;
    d->vy = vy;
    d->r = r;
    d->invMass = 1.0f / (CLOTH_DISC_DENSITY * CLOTH_PI * r * r);
    d->tint = (float)(9 + (int)(c->discBorn % 5u)) / 15.0f;
    d->alive = 1;
    d->born = c->discBorn++;
    return slot;
}

/* ---- Breaking ------------------------------------------------------------------- */

static void kill_link(Cloth *c, int k)
{
    ClothLink *l = &c->link[k];
    if (!l->alive) return;
    l->alive = 0;
    l->force = 0.0f;
    if (l->kind == CLOTH_THREAD) {
        c->threadsAlive--;
        c->threadsBroken++;
    }
}

static int path_whole(const Cloth *c, int d0, int d1)
{
    if (d0 < 0 || !c->link[d0].alive) return 0;
    return d1 < 0 || c->link[d1].alive;
}

/* Removes the soft links whose threads are gone. Dependencies always point at
 * threads, which have none themselves, so one pass settles everything. */
static void apply_deps(Cloth *c)
{
    for (int k = 0; k < c->linkCount; k++) {
        const ClothLink *l = &c->link[k];
        if (!l->alive || (l->dep[0] < 0 && l->dep[2] < 0)) continue;
        if (!path_whole(c, l->dep[0], l->dep[1]) && !path_whole(c, l->dep[2], l->dep[3])) kill_link(c, k);
    }
}

static float cross2(float ax, float ay, float bx, float by, float px, float py)
{
    return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

int cloth_cut(Cloth *c, float x0, float y0, float x1, float y1)
{
    if (!isfinite(x0) || !isfinite(y0) || !isfinite(x1) || !isfinite(y1)) return 0;
    if (x0 == x1 && y0 == y1) return 0;
    const float minX = fminf(x0, x1), maxX = fmaxf(x0, x1), minY = fminf(y0, y1), maxY = fmaxf(y0, y1);
    int cut = 0, any = 0;
    for (int k = 0; k < c->linkCount; k++) {
        const ClothLink *l = &c->link[k];
        if (!l->alive) continue;
        const float ax = c->x[l->a], ay = c->y[l->a], bx = c->x[l->b], by = c->y[l->b];
        if (fmaxf(ax, bx) < minX || fminf(ax, bx) > maxX || fmaxf(ay, by) < minY || fminf(ay, by) > maxY)
            continue;
        /* Proper crossing: each segment's ends lie on opposite sides of the other. */
        const float d1 = cross2(x0, y0, x1, y1, ax, ay), d2 = cross2(x0, y0, x1, y1, bx, by);
        const float d3 = cross2(ax, ay, bx, by, x0, y0), d4 = cross2(ax, ay, bx, by, x1, y1);
        if (!((d1 > 0.0f) != (d2 > 0.0f) && (d3 > 0.0f) != (d4 > 0.0f))) continue;
        if (l->kind == CLOTH_THREAD) cut++;
        kill_link(c, k);
        any = 1;
    }
    if (any) apply_deps(c);
    return cut;
}

/* ---- Grabbing ------------------------------------------------------------------- */

int cloth_nearest_node(const Cloth *c, float x, float y, float maxDist)
{
    int best = -1;
    float bestD2 = maxDist * maxDist;
    for (int i = 0; i < c->nodeCount; i++) {
        float dx = c->x[i] - x, dy = c->y[i] - y, d2 = dx * dx + dy * dy;
        if (d2 < bestD2) {
            bestD2 = d2;
            best = i;
        }
    }
    return best;
}

static float clamp_to(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

void cloth_grab(Cloth *c, int node)
{
    if (c->grab >= 0) cloth_release(c);
    if (node < 0 || node >= c->nodeCount) return;
    c->grab = node;
    c->grabSavedInvMass = c->invMass[node];
    c->invMass[node] = 0.0f; /* kinematic while held: the hand wins every constraint */
    c->grabGoalX = c->grabX = c->x[node];
    c->grabGoalY = c->grabY = c->y[node];
}

void cloth_grab_move(Cloth *c, float x, float y)
{
    if (c->grab < 0 || !isfinite(x) || !isfinite(y)) return;
    c->grabGoalX = clamp_to(x, CLOTH_NODE_RADIUS, c->width - CLOTH_NODE_RADIUS);
    c->grabGoalY = clamp_to(y, CLOTH_NODE_RADIUS, c->height - CLOTH_NODE_RADIUS);
}

static void cap_speed(double *vx, double *vy)
{
    const double v2 = *vx * *vx + *vy * *vy;
    if (v2 > (double)CLOTH_MAX_SPEED * CLOTH_MAX_SPEED) {
        const double f = CLOTH_MAX_SPEED / sqrt(v2);
        *vx *= f;
        *vy *= f;
    }
}

void cloth_release(Cloth *c)
{
    int g = c->grab;
    if (g < 0) return;
    c->grab = -1;
    if (c->pinned[g]) { /* a moved pin stays where it was let go */
        c->invMass[g] = 0.0f;
        c->vx[g] = c->vy[g] = 0.0f;
    } else { /* free again, with the velocity of the hand's last substep */
        c->invMass[g] = c->grabSavedInvMass;
        cap_speed(&c->vx[g], &c->vy[g]);
    }
}

/* ---- Step ------------------------------------------------------------------------- */

/* Wind for this step at every node: a steady push along +x with gusts that
 * travel along the sheet, so a flag ripples instead of standing still. It
 * changes slowly, so once per step is enough. */
static void wind_field(Cloth *c)
{
    const float w = c->wind, t = (float)c->time;
    for (int i = 0; i < c->nodeCount; i++) {
        const float x = c->x[i], y = c->y[i];
        const float gust = 1.0f + 0.35f * sinf(1.7f * t - 0.8f * x) * sinf(0.9f * t + 0.5f * y);
        c->windX[i] = w * gust;
        c->windY[i] = w * 0.25f * sinf(2.3f * t - 1.1f * x + 0.4f * y);
    }
}

/* Discs against nodes and against each other: non-penetration as a position
 * constraint with zero compliance, split by inverse mass. Velocities follow
 * from the positions, so momentum passes between disc and cloth. */
static void collide_discs(Cloth *c, const int *near)
{
    for (int k = 0; k < CLOTH_MAX_DISCS; k++) {
        ClothDisc *d = &c->disc[k];
        if (!d->alive) continue;
        if (near[k]) {
            const double reach = d->r + CLOTH_NODE_RADIUS, reach2 = reach * reach;
            for (int i = 0; i < c->nodeCount; i++) {
                /* Pins are where the cloth is sewn to its rod or pole; discs
                 * pass in front of those, and only the cloth stops them. */
                if (c->pinned[i]) continue;
                const double dx = c->x[i] - d->x, dy = c->y[i] - d->y;
                if (dx > reach || dx < -reach || dy > reach || dy < -reach) continue;
                const double d2 = dx * dx + dy * dy;
                if (d2 >= reach2) continue;
                double dist = sqrt(d2), nx = 0.0, ny = 1.0;
                if (dist > 1e-6) {
                    nx = dx / dist;
                    ny = dy / dist;
                }
                const double wi = c->invMass[i], w = wi + d->invMass;
                const double push = (reach - dist) / w;
                c->x[i] += nx * push * wi;
                c->y[i] += ny * push * wi;
                d->x -= nx * push * d->invMass;
                d->y -= ny * push * d->invMass;
            }
        }
        for (int m = k + 1; m < CLOTH_MAX_DISCS; m++) {
            ClothDisc *e = &c->disc[m];
            if (!e->alive) continue;
            const double dx = e->x - d->x, dy = e->y - d->y, reach = d->r + e->r;
            const double d2 = dx * dx + dy * dy;
            if (d2 >= reach * reach) continue;
            double dist = sqrt(d2), nx = 0.0, ny = 1.0;
            if (dist > 1e-6) {
                nx = dx / dist;
                ny = dy / dist;
            }
            const double push = (reach - dist) / (d->invMass + e->invMass);
            d->x -= nx * push * d->invMass;
            d->y -= ny * push * d->invMass;
            e->x += nx * push * e->invMass;
            e->y += ny * push * e->invMass;
        }
    }
}

static void keep_nodes_inside(Cloth *c)
{
    const float r = CLOTH_NODE_RADIUS, x1 = c->width - r, y1 = c->height - r;
    for (int i = 0; i < c->nodeCount; i++) {
        if (c->invMass[i] == 0.0f) continue;
        if (c->y[i] < r) {
            c->y[i] = r;
            c->x[i] -= (c->x[i] - c->px[i]) * FLOOR_FRICTION; /* torn scraps stop on the floor */
        }
        if (c->y[i] > y1) c->y[i] = y1;
        if (c->x[i] < r) c->x[i] = r;
        if (c->x[i] > x1) c->x[i] = x1;
    }
}

static int keep_disc_inside(const Cloth *c, ClothDisc *d)
{
    int hit = 0;
    if (d->y < d->r) {
        d->y = d->r;
        hit |= HIT_FLOOR;
    }
    if (d->y > c->height - d->r) {
        d->y = c->height - d->r;
        hit |= HIT_CEILING;
    }
    if (d->x < d->r) {
        d->x = d->r;
        hit |= HIT_LEFT;
    }
    if (d->x > c->width - d->r) {
        d->x = c->width - d->r;
        hit |= HIT_RIGHT;
    }
    return hit;
}

void cloth_step(Cloth *c, float dt)
{
    if (!(dt > 0.0f)) return;
    const int n = c->substeps < 1 ? 1 : c->substeps > 64 ? 64 : c->substeps;
    const double h = (double)dt / n, h2 = h * h, invH = 1.0 / h, invH2 = 1.0 / h2;
    const int nodes = c->nodeCount;

    for (int i = 0; i < nodes; i++) {
        c->lastX[i] = c->x[i];
        c->lastY[i] = c->y[i];
    }
    for (int k = 0; k < c->linkCount; k++) c->link[k].lambdaSum = 0.0f;

    /* Which discs can reach the sheet during this step at all: a cheap test
     * against the sheet's bounding box saves the node loop for the rest. */
    int near[CLOTH_MAX_DISCS];
    float bx0 = INFINITY, by0 = INFINITY, bx1 = -INFINITY, by1 = -INFINITY;
    for (int i = 0; i < nodes; i++) {
        bx0 = fminf(bx0, c->x[i]);
        bx1 = fmaxf(bx1, c->x[i]);
        by0 = fminf(by0, c->y[i]);
        by1 = fmaxf(by1, c->y[i]);
    }
    const float travel = 2.0f * CLOTH_MAX_SPEED * dt; /* node and disc may close at twice the cap */
    for (int k = 0; k < CLOTH_MAX_DISCS; k++) {
        ClothDisc *d = &c->disc[k];
        near[k] = 0;
        if (!d->alive) continue;
        d->lastX = d->x;
        d->lastY = d->y;
        const float m = d->r + CLOTH_NODE_RADIUS + travel;
        near[k] = nodes > 0 && d->x > bx0 - m && d->x < bx1 + m && d->y > by0 - m && d->y < by1 + m;
    }

    const int windy = c->wind > 0.0f;
    if (windy) wind_field(c);

    /* The held node goes from where it is towards the hand, no faster than
     * grabMaxSpeed, spread evenly over the substeps. */
    const int g = c->grab;
    double gx0 = 0.0, gy0 = 0.0;
    if (g >= 0) {
        gx0 = c->x[g];
        gy0 = c->y[g];
        double dx = c->grabGoalX - gx0, dy = c->grabGoalY - gy0, d = sqrt(dx * dx + dy * dy);
        const double most = (double)c->grabMaxSpeed * dt;
        if (d > most) {
            dx *= most / d;
            dy *= most / d;
        }
        c->grabX = gx0 + dx;
        c->grabY = gy0 + dy;
    }

    const double ch = (double)c->drag * h, keep = 1.0 / (1.0 + ch);
    double preVx[CLOTH_MAX_DISCS] = {0}, preVy[CLOTH_MAX_DISCS] = {0};

    for (int s = 0; s < n; s++) {
        /* 1. Predict. Drag towards the wind is implicit, v' = (v + c h w) /
         * (1 + c h), so it is stable for any drag; then gravity and extra
         * forces, explicitly. Drag goes first so that it acts only on the
         * velocity a node already has: a node at rest gains exactly g h, and
         * the forces the links report at rest are exactly the weights they
         * hold, whatever the drag (with drag after gravity they read low by
         * a factor 1 / (1 + c h)). */
        for (int i = 0; i < nodes; i++) {
            c->px[i] = c->x[i];
            c->py[i] = c->y[i];
            const double im = c->invMass[i];
            if (im == 0.0) continue; /* pinned, or held: moved below */
            const double wx = windy ? c->windX[i] : 0.0, wy = windy ? c->windY[i] : 0.0;
            double vx = (c->vx[i] + ch * wx) * keep;
            double vy = (c->vy[i] + ch * wy) * keep;
            vx += h * (c->fx[i] * im);
            vy += h * (c->fy[i] * im - c->gravity);
            cap_speed(&vx, &vy);
            c->vx[i] = vx;
            c->vy[i] = vy;
            c->x[i] += vx * h;
            c->y[i] += vy * h;
        }
        if (g >= 0) {
            const double f = (double)(s + 1) / (double)n;
            c->x[g] = gx0 + (c->grabX - gx0) * f;
            c->y[g] = gy0 + (c->grabY - gy0) * f;
        }
        for (int k = 0; k < CLOTH_MAX_DISCS; k++) {
            ClothDisc *d = &c->disc[k];
            if (!d->alive) continue;
            d->px = d->x;
            d->py = d->y;
            d->vy -= c->gravity * h;
            cap_speed(&d->vx, &d->vy);
            preVx[k] = d->vx;
            preVy[k] = d->vy;
            d->x += d->vx * h;
            d->y += d->vy * h;
        }

        /* 2. One XPBD pass over the links. lambda starts at 0 in every
         * substep, so with one pass the multiplier is just dlambda. */
        for (int k = 0; k < c->linkCount; k++) {
            ClothLink *l = &c->link[k];
            if (!l->alive) continue;
            const int a = l->a, b = l->b;
            const double wa = c->invMass[a], wb = c->invMass[b], w = wa + wb;
            if (w == 0.0) continue;
            const double dx = c->x[b] - c->x[a], dy = c->y[b] - c->y[a];
            const double d2 = dx * dx + dy * dy;
            if (d2 < 1e-12) continue;
            const double d = sqrt(d2), C = d - l->rest;
            if (l->kind == CLOTH_THREAD && C <= 0.0) continue; /* a slack thread pushes nothing */
            const double dl = -C / (w + l->compliance * invH2);
            const double sx = dx / d * dl, sy = dy / d * dl;
            c->x[a] -= wa * sx;
            c->y[a] -= wa * sy;
            c->x[b] += wb * sx;
            c->y[b] += wb * sy;
            l->lambdaSum += dl;
        }

        /* 3. Collisions, after the links, so nothing is left inside a disc. */
        collide_discs(c, near);
        keep_nodes_inside(c);

        /* 4. Velocities from the change in position. */
        for (int i = 0; i < nodes; i++) {
            if (c->invMass[i] == 0.0f && i != g) continue;
            c->vx[i] = (c->x[i] - c->px[i]) * invH;
            c->vy[i] = (c->y[i] - c->py[i]) * invH;
        }
        for (int k = 0; k < CLOTH_MAX_DISCS; k++) {
            ClothDisc *d = &c->disc[k];
            if (!d->alive) continue;
            const int hit = keep_disc_inside(c, d);
            d->vx = (d->x - d->px) * invH;
            d->vy = (d->y - d->py) * invH;
            /* Position projection alone stops a disc dead at a wall; give back
             * a share of the speed it arrived with (the velocity pass of
             * "small steps" XPBD), and let the floor slow a sliding disc. */
            if ((hit & HIT_FLOOR) && preVy[k] < -BOUNCE_MIN_SPEED) d->vy = -DISC_RESTITUTION * preVy[k];
            if ((hit & HIT_CEILING) && preVy[k] > BOUNCE_MIN_SPEED) d->vy = -DISC_RESTITUTION * preVy[k];
            if ((hit & HIT_LEFT) && preVx[k] < -BOUNCE_MIN_SPEED) d->vx = -DISC_RESTITUTION * preVx[k];
            if ((hit & HIT_RIGHT) && preVx[k] > BOUNCE_MIN_SPEED) d->vx = -DISC_RESTITUTION * preVx[k];
            if (hit & HIT_FLOOR) {
                const double slow = DISC_FRICTION * c->gravity * h;
                d->vx = fabs(d->vx) <= slow ? 0.0 : d->vx - copysign(slow, d->vx);
            }
        }
    }

    /* Forces and breaking. A link's force in one substep is lambda / h^2; a
     * thread breaks when its mean over the step passes its breaking force.
     * The mean is over 1/60 s: a single substep's impulse (a slack thread
     * snapping taut) is not allowed to decide alone, much as a real thread's
     * stretch spreads a jerk over a few milliseconds. See README.md. */
    const double toForce = -1.0 / ((double)n * h2); /* tension positive */
    float peak = 0.0f;
    int broke = 0;
    for (int k = 0; k < c->linkCount; k++) {
        ClothLink *l = &c->link[k];
        if (!l->alive) continue;
        l->force = (float)(l->lambdaSum * toForce);
        if (l->kind != CLOTH_THREAD || l->breakForce <= 0.0f) continue;
        const float ratio = l->force / l->breakForce;
        /* The peak is taken before breaking, so a thread that snaps in this
         * step shows by how much it overshot its strength. */
        if (ratio > peak) peak = ratio;
        if (ratio > 1.0f) {
            kill_link(c, k);
            broke = 1;
        }
    }
    if (broke) apply_deps(c);
    c->peakRatio = peak;
    c->time += dt;
}

/* ---- Reference shape ---------------------------------------------------------------- */

/* Pure mathematics, not part of the solver: the demo's Chain scene and test.c
 * both compare the chain with this curve. The catenary through two pins at
 * the same height, D apart, for a chain of length S > D is
 * y = y_pin - a (cosh(D / 2a) - cosh((x - x_mid) / a)), where a solves
 * 2 a sinh(D / 2a) = S. The left side falls from infinity to D as a grows, so
 * bisection on a always finds the root. */
double cloth_catenary_a(double D, double S)
{
    double lo = D / 400.0, hi = 1e6;
    for (int i = 0; i < 300; i++) {
        double mid = 0.5 * (lo + hi);
        if (2.0 * mid * sinh(D / (2.0 * mid)) > S) lo = mid; /* too long: a must grow */
        else hi = mid;
    }
    return 0.5 * (lo + hi);
}
