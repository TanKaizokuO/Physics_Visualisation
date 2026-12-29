// Floating rigid bodies. Each is a shell of boundary particles, like the walls but
// moving. The fluid pair loop run on those particles gives the exact reaction, so
// buoyancy and drag need no code of their own.
#include "fluid.h"
#include <math.h>
#include <string.h>

#define PI_F 3.14159265f
// The water feels a body as slightly larger than its outline. Weight is computed
// for that larger shape so that floating depth matches the relative density.
#define SKIN_OUT     (0.5f * DX)
#define MIN_HALF     (2.0f * DX)
#define MAX_HALF     0.8f
#define BODY_VMAX    (0.5f * VMAX)        // centre and rim each, so a particle stays below VMAX
#define CONTACT_R    (0.5f * DX)          // outer particles sit this far inside the outline
#define CONTACT_PUSH 60.0f                // share of an overlap removed per second
#define CONTACT_VMAX 0.5f                 // overlap is never removed faster than this
#define FRICTION     0.35f
#define GRAB_W       25.0f                // mouse spring, rad/s, critically damped
#define GRAB_ACCEL   (8.0f * GRAVITY)

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// Radius of the circle around the whole body.
static float reach_of(const Body *b) { return b->round ? b->hw : hypotf(b->hw, b->hh); }

// Signed distance from (x,y) to the outline, negative inside, and the outward
// direction of the nearest part of it.
static float shape_sdf(const Body *b, float x, float y, float *nx, float *ny) {
    float dx = x - b->x, dy = y - b->y;
    if (b->round) {
        float r = sqrtf(dx * dx + dy * dy);
        *nx = r > 0 ? dx / r : 0;
        *ny = r > 0 ? dy / r : 1;
        return r - b->hw;
    }
    float u = b->c * dx + b->s * dy, v = -b->s * dx + b->c * dy;
    float du = fabsf(u) - b->hw, dv = fabsf(v) - b->hh, mu, mv, d;
    if (du > 0 || dv > 0) {
        mu = du > 0 ? du : 0;
        mv = dv > 0 ? dv : 0;
        d = sqrtf(mu * mu + mv * mv);
        mu /= d; mv /= d;
    } else {
        d = du > dv ? du : dv;
        mu = du > dv;
        mv = 1 - mu;
    }
    mu = u < 0 ? -mu : mu;
    mv = v < 0 ? -mv : mv;
    *nx = b->c * mu - b->s * mv;
    *ny = b->s * mu + b->c * mv;
    return d;
}

float body_sdf(const Fluid *f, int i, float x, float y) {
    float nx, ny;
    return shape_sdf(&f->body[i], x, y, &nx, &ny);
}

int body_at(const Fluid *f, float x, float y) {
    for (int i = f->nbody - 1; i >= 0; i--)
        if (body_sdf(f, i, x, y) <= 0) return i;
    return -1;
}

bool body_blocks(const Fluid *f, float x, float y, float margin) {
    for (int i = 0; i < f->nbody; i++)
        if (body_sdf(f, i, x, y) < margin) return true;
    return false;
}

static void add_particle(Fluid *f, int owner, float lx, float ly, bool outer) {
    const Body *b = &f->body[owner];
    int k = f->nbp++, i = BODY0 + k;
    f->bp_body[k] = (uint8_t)owner;
    f->bp_outer[k] = outer;
    f->bp_x[k] = lx;
    f->bp_y[k] = ly;
    f->x[i] = b->x + b->c * lx - b->s * ly;
    f->y[i] = b->y + b->s * lx + b->c * ly;
    f->vx[i] = f->vy[i] = f->vxe[i] = f->vye[i] = 0;
    f->s[i] = f->se[i] = 0;
    f->ax[i] = f->ay[i] = f->ds[i] = 0;
}

// Only as many layers as the fluid can reach, like the tank wall. With emit false
// the particles are only counted.
static int shell(Fluid *f, int owner, bool emit) {
    const Body *b = &f->body[owner];
    int count = 0;
    if (b->round) {
        for (int l = 0; l < WALL_LAYERS; l++) {
            float r = b->hw - (l + 0.5f) * DX;
            if (r <= 0) break;
            int n = (int)lroundf(2 * PI_F * r / DX);
            n = n < 1 ? 1 : n;
            for (int k = 0; k < n; k++, count++) {
                float a = 2 * PI_F * (k + 0.5f * (l & 1)) / n;
                if (emit) add_particle(f, owner, r * cosf(a), r * sinf(a), l == 0);
            }
        }
    } else {
        int nx = (int)lroundf(2 * b->hw / DX), ny = (int)lroundf(2 * b->hh / DX);
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++) {
                int ex = i < nx - 1 - i ? i : nx - 1 - i, ey = j < ny - 1 - j ? j : ny - 1 - j;
                int depth = ex < ey ? ex : ey;
                if (depth >= WALL_LAYERS) continue;
                if (emit) add_particle(f, owner, (i + 0.5f) * DX - b->hw, (j + 0.5f) * DX - b->hh, depth == 0);
                count++;
            }
    }
    return count;
}

static bool add_body(Fluid *f, Body b) {
    if (f->nbody >= MAX_BODIES) return false;
    b.density = clampf(b.density, 0.2f, 6.0f);
    float ex = b.round ? b.hw : fabsf(b.c) * b.hw + fabsf(b.s) * b.hh;
    float ey = b.round ? b.hw : fabsf(b.s) * b.hw + fabsf(b.c) * b.hh;
    b.x = clampf(b.x, ex, TANK_W - ex);
    b.y = clampf(b.y, ey, TANK_H - ey);

    float w = 2 * (b.hw + SKIN_OUT), h = 2 * (b.hh + SKIN_OUT), r = b.hw + SKIN_OUT;
    float m = b.density * RHO0 * (b.round ? PI_F * r * r : w * h);
    float inertia = m * (b.round ? 0.5f * r * r : (w * w + h * h) / 12);
    b.m = m;
    b.inv_m = 1 / m;
    b.inertia = inertia;
    b.inv_i = 1 / inertia;

    int owner = f->nbody;
    f->body[owner] = b;
    if (f->nbp + shell(f, owner, false) > MAX_BODY_P) return false;
    f->nbody++;
    shell(f, owner, true);

    // Fluid caught inside the new body is removed.
    for (int i = f->nf - 1; i >= 0; i--)
        if (body_sdf(f, owner, f->x[i], f->y[i]) < 0.5f * DX) fluid_remove(f, i);
    f->dirty = true;
    return true;
}

// Sizes snap to whole particle spacings so the particles fill the outline.
bool body_add_box(Fluid *f, float x, float y, float w, float h, float angle, float density) {
    float hw = 0.5f * DX * roundf(clampf(w / 2, MIN_HALF, MAX_HALF) * 2 / DX);
    float hh = 0.5f * DX * roundf(clampf(h / 2, MIN_HALF, MAX_HALF) * 2 / DX);
    return add_body(f, (Body){ .x = x, .y = y, .angle = angle, .c = cosf(angle), .s = sinf(angle),
                               .hw = hw, .hh = hh, .density = density });
}

bool body_add_ball(Fluid *f, float x, float y, float r, float density) {
    r = clampf(r, MIN_HALF, MAX_HALF);
    return add_body(f, (Body){ .x = x, .y = y, .c = 1, .hw = r, .hh = r, .density = density, .round = true });
}

void body_remove(Fluid *f, int i) {
    if (i < 0 || i >= f->nbody) return;
    int last = f->nbody - 1, n = 0;
    float *a[] = { f->x, f->y, f->vx, f->vy, f->s, f->vxe, f->vye, f->se, f->ax, f->ay, f->ds };
    for (int k = 0; k < f->nbp; k++) {
        if (f->bp_body[k] == i) continue;
        for (size_t j = 0; j < sizeof a / sizeof *a; j++) a[j][BODY0 + n] = a[j][BODY0 + k];
        f->bp_body[n] = f->bp_body[k] == last ? (uint8_t)i : f->bp_body[k];
        f->bp_outer[n] = f->bp_outer[k];
        f->bp_x[n] = f->bp_x[k];
        f->bp_y[n] = f->bp_y[k];
        n++;
    }
    f->nbp = n;
    f->body[i] = f->body[last];
    f->nbody = last;
    if (f->grab == i) f->grab = -1;
    else if (f->grab == last) f->grab = i;
    f->dirty = true;
}

// The body slots were just sorted by cell; order[] says where each came from.
void bodies_sorted(Fluid *f) {
    uint8_t owner[MAX_BODY_P], outer[MAX_BODY_P];
    float lx[MAX_BODY_P], ly[MAX_BODY_P];
    const size_t n = (size_t)f->nbp;
    for (size_t k = 0; k < n; k++) {
        int from = f->order[k] - BODY0;
        owner[k] = f->bp_body[from];
        outer[k] = f->bp_outer[from];
        lx[k] = f->bp_x[from];
        ly[k] = f->bp_y[from];
    }
    memcpy(f->bp_body, owner, n);
    memcpy(f->bp_outer, outer, n);
    memcpy(f->bp_x, lx, n * sizeof *lx);
    memcpy(f->bp_y, ly, n * sizeof *ly);
    memcpy(f->xref + BODY0, f->x + BODY0, n * sizeof(float));
    memcpy(f->yref + BODY0, f->y + BODY0, n * sizeof(float));
}

// Sum the fluid's push on each body. Gravity is in ax, ay and is taken out again.
void bodies_collect(Fluid *f) {
    for (int b = 0; b < f->nbody; b++) f->body[b].fx = f->body[b].fy = f->body[b].torque = 0;
    for (int k = 0; k < f->nbp; k++) {
        int i = BODY0 + k;
        Body *b = &f->body[f->bp_body[k]];
        float fx = RHO0 * VOL * (f->ax[i] - f->gx), fy = RHO0 * VOL * (f->ay[i] - f->gy);
        b->fx += fx;
        b->fy += fy;
        b->torque += (f->x[i] - b->x) * fy - (f->y[i] - b->y) * fx;
    }
}

// Stop body a moving into an obstacle (b, or fixed when b is NULL) at point
// (px,py). (nx,ny) points from the obstacle into a.
static void contact(Body *a, Body *b, float px, float py, float nx, float ny, float depth) {
    float rax = px - a->x, ray = py - a->y, rbx = 0, rby = 0;
    float vx = a->vx - a->w * ray, vy = a->vy + a->w * rax;
    if (b) {
        rbx = px - b->x;
        rby = py - b->y;
        vx -= b->vx - b->w * rby;
        vy -= b->vy + b->w * rbx;
    }
    float target = CONTACT_PUSH * depth;
    target = target < CONTACT_VMAX ? target : CONTACT_VMAX;
    float vn = vx * nx + vy * ny;
    if (vn >= target) return;

    float tx = -ny, ty = nx;
    float an = rax * ny - ray * nx, at = rax * ty - ray * tx;
    float kn = a->inv_m + an * an * a->inv_i, kt = a->inv_m + at * at * a->inv_i;
    if (b) {
        float bn = rbx * ny - rby * nx, bt = rbx * ty - rby * tx;
        kn += b->inv_m + bn * bn * b->inv_i;
        kt += b->inv_m + bt * bt * b->inv_i;
    }
    float jn = (target - vn) / kn;
    float jt = clampf(-(vx * tx + vy * ty) / kt, -FRICTION * jn, FRICTION * jn);
    float jx = jn * nx + jt * tx, jy = jn * ny + jt * ty;
    a->vx += jx * a->inv_m;
    a->vy += jy * a->inv_m;
    a->w += (rax * jy - ray * jx) * a->inv_i;
    if (b) {
        b->vx -= jx * b->inv_m;
        b->vy -= jy * b->inv_m;
        b->w -= (rbx * jy - rby * jx) * b->inv_i;
    }
}

// The outer particles of a body are its sample points against the tank and other
// bodies. Drawn walls are points tested against the body's outline.
static void contacts(Fluid *f) {
    for (int k = 0; k < f->nbp; k++) {
        if (!f->bp_outer[k]) continue;
        int own = f->bp_body[k];
        Body *a = &f->body[own];
        float x = f->x[BODY0 + k], y = f->y[BODY0 + k];
        if (x < CONTACT_R)          contact(a, NULL, x, y, 1, 0, CONTACT_R - x);
        if (x > TANK_W - CONTACT_R) contact(a, NULL, x, y, -1, 0, x - (TANK_W - CONTACT_R));
        if (y < CONTACT_R)          contact(a, NULL, x, y, 0, 1, CONTACT_R - y);
        if (y > TANK_H - CONTACT_R) contact(a, NULL, x, y, 0, -1, y - (TANK_H - CONTACT_R));
        for (int o = 0; o < f->nbody; o++) {
            Body *b = &f->body[o];
            float dx = x - b->x, dy = y - b->y, far = reach_of(b) + CONTACT_R;
            if (o == own || dx * dx + dy * dy >= far * far) continue;
            float nx, ny, d = shape_sdf(b, x, y, &nx, &ny);
            if (d < CONTACT_R) contact(a, b, x, y, nx, ny, CONTACT_R - d);
        }
    }

    if (f->walls_dirty) return;           // the wall cells are stale until the rebuild
    for (int o = 0; o < f->nbody; o++) {
        Body *a = &f->body[o];
        float far = reach_of(a) + CONTACT_R;
        int x0 = (int)((a->x - far + GRID_PAD) / CELL) + 1, x1 = (int)((a->x + far + GRID_PAD) / CELL) + 1;
        int y0 = (int)((a->y - far + GRID_PAD) / CELL) + 1, y1 = (int)((a->y + far + GRID_PAD) / CELL) + 1;
        x0 = x0 < 1 ? 1 : x0;
        y0 = y0 < 1 ? 1 : y0;
        x1 = x1 > GRID_NX - 2 ? GRID_NX - 2 : x1;
        y1 = y1 > GRID_NY - 2 ? GRID_NY - 2 : y1;
        for (int cy = y0; cy <= y1; cy++)
            for (int i = f->cell_w[cy * GRID_NX + x0]; i < f->cell_w[cy * GRID_NX + x1 + 1]; i++) {
                float x = f->x[i], y = f->y[i], dx = x - a->x, dy = y - a->y;
                if (dx * dx + dy * dy >= far * far) continue;
                if (x < 0 || x > TANK_W || y < 0 || y > TANK_H) continue;    // tank, done above
                float nx, ny, d = shape_sdf(a, x, y, &nx, &ny);
                if (d < CONTACT_R) contact(a, NULL, x, y, -nx, -ny, CONTACT_R - d);
            }
    }
}

// A damped spring from the grabbed point to the mouse, applied for one step.
static void grab_force(Fluid *f) {
    Body *b = &f->body[f->grab];
    float rx = b->c * f->grab_x - b->s * f->grab_y, ry = b->s * f->grab_x + b->c * f->grab_y;
    float ax = GRAB_W * GRAB_W * (f->grab_tx - b->x - rx) - 2 * GRAB_W * (b->vx - b->w * ry);
    float ay = GRAB_W * GRAB_W * (f->grab_ty - b->y - ry) - 2 * GRAB_W * (b->vy + b->w * rx);
    float a = sqrtf(ax * ax + ay * ay);
    if (a > GRAB_ACCEL) { ax *= GRAB_ACCEL / a; ay *= GRAB_ACCEL / a; }
    b->vx += DT * (ax - f->gx);           // the hand also carries the weight
    b->vy += DT * (ay - f->gy);
    b->w += DT * ((rx * ay - ry * ax) * b->m * b->inv_i - 2 * b->w);
}

bool body_grab(Fluid *f, float x, float y) {
    int i = body_at(f, x, y);
    if (i < 0) return false;
    const Body *b = &f->body[i];
    float dx = x - b->x, dy = y - b->y;
    f->grab = i;
    f->grab_x = b->c * dx + b->s * dy;
    f->grab_y = -b->s * dx + b->c * dy;
    body_drag(f, x, y);
    return true;
}

void body_drag(Fluid *f, float x, float y) {
    f->grab_tx = clampf(x, 0, TANK_W);
    f->grab_ty = clampf(y, 0, TANK_H);
}

void body_release(Fluid *f) { f->grab = -1; }

// Same leapfrog as the fluid, then the particles are placed on the new pose.
// Returns the largest squared displacement since the last neighbor rebuild.
float bodies_integrate(Fluid *f) {
    float ovx[MAX_BODIES], ovy[MAX_BODIES], ow[MAX_BODIES];
    for (int i = 0; i < f->nbody; i++) {
        Body *b = &f->body[i];
        ovx[i] = b->vx; ovy[i] = b->vy; ow[i] = b->w;
        b->vx += DT * (b->fx * b->inv_m + f->gx);
        b->vy += DT * (b->fy * b->inv_m + f->gy);
        b->w += DT * b->torque * b->inv_i;
    }
    if (f->grab >= 0) grab_force(f);
    contacts(f);

    float evx[MAX_BODIES], evy[MAX_BODIES], ew[MAX_BODIES];
    for (int i = 0; i < f->nbody; i++) {
        Body *b = &f->body[i];
        float v = sqrtf(b->vx * b->vx + b->vy * b->vy), reach = reach_of(b);
        if (v > BODY_VMAX) { b->vx *= BODY_VMAX / v; b->vy *= BODY_VMAX / v; f->clamped_speed++; }
        b->w = clampf(b->w, -BODY_VMAX / reach, BODY_VMAX / reach);
        if (v + fabsf(b->w) * reach > SLEEP_SPEED) f->calm_steps = 0;

        b->x = clampf(b->x + DT * b->vx, 0, TANK_W);
        b->y = clampf(b->y + DT * b->vy, 0, TANK_H);
        b->angle += DT * b->w;
        if (b->angle > PI_F) b->angle -= 2 * PI_F;
        if (b->angle < -PI_F) b->angle += 2 * PI_F;
        b->c = cosf(b->angle);
        b->s = sinf(b->angle);
        // Extrapolate from the change that really happened, contacts included.
        // Using the forces alone would tell the fluid that a body lying on the
        // floor keeps sinking, and water would slowly creep into it.
        evx[i] = b->vx + 0.5f * (b->vx - ovx[i]);
        evy[i] = b->vy + 0.5f * (b->vy - ovy[i]);
        ew[i] = b->w + 0.5f * (b->w - ow[i]);
    }

    float disp = 0;
    for (int k = 0; k < f->nbp; k++) {
        int i = BODY0 + k, o = f->bp_body[k];
        const Body *b = &f->body[o];
        float rx = b->c * f->bp_x[k] - b->s * f->bp_y[k], ry = b->s * f->bp_x[k] + b->c * f->bp_y[k];
        f->x[i] = b->x + rx;
        f->y[i] = b->y + ry;
        f->vx[i] = b->vx - b->w * ry;
        f->vy[i] = b->vy + b->w * rx;
        f->vxe[i] = evx[o] - ew[o] * ry;
        f->vye[i] = evy[o] + ew[o] * rx;

        // Density as for a wall: it pushes but never pulls.
        float t = f->s[i] + DT * f->ds[i];
        f->s[i] = t > 0 ? t : 0;
        float e = f->s[i] + 0.5f * DT * f->ds[i];
        f->se[i] = e > 0 ? e : 0;

        float dx = f->x[i] - f->xref[i], dy = f->y[i] - f->yref[i], d2 = dx * dx + dy * dy;
        disp = d2 > disp ? d2 : disp;
    }
    return disp;
}

void bodies_rest(Fluid *f) {
    for (int i = 0; i < f->nbody; i++) f->body[i].vx = f->body[i].vy = f->body[i].w = 0;
    for (int i = BODY0; i < BODY0 + f->nbp; i++) f->vx[i] = f->vy[i] = f->vxe[i] = f->vye[i] = 0;
}
