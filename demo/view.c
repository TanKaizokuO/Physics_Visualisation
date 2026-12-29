/* Drawing, and the little state it needs: last step's positions for smooth
 * motion, and each circle's pressure. */
#include "demo.h"
#include "raylib.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define TOP 40          /* pixels kept above the world for the status line */
#define FAST 10.0f      /* m/s at the red end of the speed scale */
#define MIN_SCALE 5.0f  /* newtons; lowest top of the pressure scale */

static PeId prevId[PE_MAX_BODIES];
static float prevX[PE_MAX_BODIES], prevY[PE_MAX_BODIES], prevAngle[PE_MAX_BODIES];
static float pressure[PE_MAX_BODIES];
static PeId pressureId[PE_MAX_BODIES];
static float pressureScale = MIN_SCALE;

static Texture2D disc;
static float scale = 1, offX, offY;

/* ---- state (no drawing) ---- */

void view_reset(void)
{
    /* A new scene reuses the same handles, so they all have to be forgotten. */
    memset(prevId, 0, sizeof prevId);
    memset(pressureId, 0, sizeof pressureId);
    memset(pressure, 0, sizeof pressure);
    pressureScale = MIN_SCALE;
}

void view_before_step(const PeWorld *w)
{
    for (int i = 0; i < w->slotCount; i++) {
        prevId[i] = pe_id_at(w, i);
        prevX[i] = w->body[i].x;
        prevY[i] = w->body[i].y;
        prevAngle[i] = w->angle[i];
    }
}

void view_position(const PeWorld *w, int slot, float alpha, float *x, float *y, float *angle)
{
    *x = w->body[slot].x;
    *y = w->body[slot].y;
    *angle = w->angle[slot];
    if (prevId[slot] == 0 || prevId[slot] != pe_id_at(w, slot)) return; /* new here */
    *x = prevX[slot] + (*x - prevX[slot]) * alpha;
    *y = prevY[slot] + (*y - prevY[slot]) * alpha;
    *angle = prevAngle[slot] + (*angle - prevAngle[slot]) * alpha;
}

void view_after_step(const PeWorld *w)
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

float view_pressure(int slot)
{
    return pressure[slot];
}

/* ---- window ---- */

void view_init(void)
{
    Image img = GenImageColor(64, 64, BLANK);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float dx = (float)x - 31.5f, dy = (float)y - 31.5f, d = sqrtf(dx * dx + dy * dy);
            float alpha = fminf(fmaxf(31.5f - d, 0), 1);
            bool line = fabsf(dy) < 3 && dx > 0; /* a spoke, so spin is visible */
            unsigned char v = line ? 120 : d > 27 ? 190 : 255;
            ImageDrawPixel(&img, x, y, (Color){v, v, v, (unsigned char)(alpha * 255)});
        }
    disc = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&disc);
    SetTextureFilter(disc, TEXTURE_FILTER_TRILINEAR);
}

void view_close(void)
{
    UnloadTexture(disc);
}

void view_layout(void)
{
    scale = fminf((float)GetScreenWidth() / WORLD_W, (float)(GetScreenHeight() - TOP) / WORLD_H);
    offX = ((float)GetScreenWidth() - WORLD_W * scale) / 2;
    offY = TOP;
}

void view_to_world(float sx, float sy, float *x, float *y)
{
    *x = (sx - offX) / scale;
    *y = WORLD_H - (sy - offY) / scale;
}

static Vector2 to_screen(float x, float y)
{
    return (Vector2){offX + x * scale, offY + (WORLD_H - y) * scale};
}

static void draw_disc(float x, float y, float radius, float angle, Color c)
{
    Vector2 p = to_screen(x, y);
    float r = radius * scale;
    DrawTexturePro(disc, (Rectangle){0, 0, 64, 64}, (Rectangle){p.x, p.y, 2 * r, 2 * r}, (Vector2){r, r},
                   -angle * RAD2DEG, c);
}

/* A colour ramp through four stops, t from 0 to 1. */
static Color ramp(ColourMode mode, float t)
{
    static const Color speed[] = {{52, 84, 170, 255}, {60, 190, 200, 255}, {240, 214, 80, 255}, {236, 70, 60, 255}};
    static const Color press[] = {{58, 66, 104, 255}, {150, 72, 160, 255}, {240, 130, 60, 255}, {255, 244, 190, 255}};
    const Color *s = mode == COLOUR_SPEED ? speed : press;
    t = fminf(fmaxf(t, 0), 1) * 3;
    int i = t >= 2 ? 2 : (int)t;
    float f = t - (float)i;
    return (Color){(unsigned char)((float)s[i].r + ((float)s[i + 1].r - (float)s[i].r) * f),
                   (unsigned char)((float)s[i].g + ((float)s[i + 1].g - (float)s[i].g) * f),
                   (unsigned char)((float)s[i].b + ((float)s[i + 1].b - (float)s[i].b) * f), 255};
}

static Color body_color(const PeWorld *w, int slot, ColourMode mode)
{
    const PeBody *b = &w->body[slot];
    if (mode == COLOUR_SPEED) return ramp(mode, hypotf(b->vx, b->vy) / FAST);
    /* square root, so that light loads still show */
    if (mode == COLOUR_PRESSURE) return ramp(mode, sqrtf(pressure[slot] / pressureScale));
    static const Color base[] = {{94, 170, 236, 255}, {176, 184, 196, 255}, {240, 128, 92, 255}, {160, 226, 226, 255}};
    Color c = base[w->material[slot] < 4 ? w->material[slot] : 0];
    if (pe_is_asleep(w, pe_id_at(w, slot)))
        c = (Color){(unsigned char)(c.r * 6 / 10), (unsigned char)(c.g * 6 / 10), (unsigned char)(c.b * 6 / 10), 255};
    return c;
}

void view_world(const PeWorld *w, ColourMode mode, float alpha)
{
    DrawRectangleLinesEx((Rectangle){offX, offY, WORLD_W * scale, WORLD_H * scale}, 2, (Color){90, 100, 120, 255});
    for (int i = 0; i < w->zoneSlots; i++) {
        const PeZone *z = &w->zone[i];
        if (!w->zoneOn[i]) continue;
        Vector2 top = to_screen(z->x0, z->y1);
        DrawRectangleV(top, (Vector2){(z->x1 - z->x0) * scale, (z->y1 - z->y0) * scale},
                       z->kind == PE_ZONE_FLUID ? (Color){40, 90, 160, 110} : (Color){150, 170, 190, 28});
    }
    for (int i = 0; i < w->segmentCount; i++) {
        const PeSegment *s = &w->segment[i];
        if (!s->active) continue;
        DrawLineEx(to_screen(s->ax, s->ay), to_screen(s->bx, s->by), 3, (Color){210, 215, 225, 255});
        if (w->belt[i] == 0) continue;
        /* Dots that travel with the belt. */
        float len = hypotf(s->bx - s->ax, s->by - s->ay);
        float shift = fmodf((float)w->stepCount * PE_DT * w->belt[i], 1);
        for (float d = shift < 0 ? shift + 1 : shift; d < len; d += 1)
            DrawCircleV(to_screen(s->ax + (s->bx - s->ax) * d / len, s->ay + (s->by - s->ay) * d / len), 4, (Color){250, 190, 70, 255});
    }
    for (int i = 0; i < w->attractorSlots; i++) {
        const PeAttractor *a = &w->attractor[i];
        if (!w->attractorOn[i] || a->body) continue;
        Vector2 p = to_screen(a->x, a->y);
        DrawCircleGradient(p, 1.5f * scale, (Color){255, 220, 130, 220}, (Color){255, 170, 60, 0});
    }
    for (int i = 0; i < w->linkSlots; i++) {
        const PeLink *l = &w->link[i];
        if (!l->active) continue;
        float ax = 0, ay = 0, bx, by, angle; /* a wall slot sits at the origin */
        if (l->a < PE_MAX_BODIES) view_position(w, l->a, alpha, &ax, &ay, &angle);
        view_position(w, l->b, alpha, &bx, &by, &angle);
        DrawLineEx(to_screen(ax + l->ox, ay + l->oy), to_screen(bx, by), 1.5f, (Color){230, 200, 110, 255});
    }
    for (int i = 0; i < w->slotCount; i++) {
        if (!pe_id_at(w, i)) continue;
        float x, y, angle;
        view_position(w, i, alpha, &x, &y, &angle);
        draw_disc(x, y, w->body[i].radius, angle, body_color(w, i, mode));
    }
}

/* What the current tool would do at (x, y). */
void view_cursor(const PeWorld *w, const Controls *c, float x, float y)
{
    Color ghost = {255, 255, 255, 150};
    if (c->tool == TOOL_ERASE) {
        Vector2 p = to_screen(x, y);
        DrawCircleLines((int)p.x, (int)p.y, ERASE_RADIUS * scale, (Color){255, 110, 100, 255});
    } else if (c->tool == TOOL_WALL) {
        float ax = c->held ? c->x0 : x, ay = c->held ? c->y0 : y, bx = x, by = y;
        snap_point(w, &ax, &ay);
        snap_point(w, &bx, &by);
        if (c->held) DrawLineEx(to_screen(ax, ay), to_screen(bx, by), 3, ghost);
        DrawCircleLines((int)to_screen(bx, by).x, (int)to_screen(bx, by).y, 6, ghost);
    } else if (c->tool == TOOL_ROPE && c->held) {
        float xs[MAX_ROPE], ys[MAX_ROPE];
        int n = rope_plan(c->x0, c->y0, x, y, xs, ys);
        DrawLineEx(to_screen(c->x0, c->y0), to_screen(x, y), 1, ghost);
        for (int i = 0; i < n; i++) draw_disc(xs[i], ys[i], ROPE_RADIUS, 0, ghost);
    }
}

void view_help(const PeWorld *w, const Controls *c, ColourMode mode, float speed)
{
    static const char *tools[] = {"hand: drag and throw", "wall: drag a line", "rope: drag (shift: unpinned)", "eraser"};
    static const char *modes[] = {"material", "speed", "pressure"};
    static const char *keys[] = {
        "Q hand   W wall   R rope   D eraser",
        "left: use tool      right: spawn",
        "arrows: tilt / strength   G reset",
        "[ ] bounce   , . friction   M reset",
        "C colour   Z slow motion",
        "space pause   N single step",
        "E explode   X delete   S sleeping",
        "1-8 scenes   H hide help",
    };
    char line[6][96];
    snprintf(line[0], sizeof line[0], "tool      %s", tools[c->tool]);
    snprintf(line[1], sizeof line[1], "gravity   %.1f m/s2, tilt %.0f deg", (double)c->gravSize,
             (double)(c->gravAngle * RAD2DEG));
    /* the values are those of material 0, which the walls and most circles use */
    snprintf(line[2], sizeof line[2], "bounce    %.2f  (%+.2f)", (double)w->materials[0].restitution, (double)c->bounce);
    snprintf(line[3], sizeof line[3], "friction  %.2f  (%+.2f)", (double)w->materials[0].friction, (double)c->friction);
    snprintf(line[4], sizeof line[4], "colour    %s", modes[mode]);
    snprintf(line[5], sizeof line[5], "time      %gx%s", (double)speed, w->sleeping ? "" : ",  sleeping off");

    const int n = (int)(sizeof keys / sizeof keys[0]), x = 12, y = TOP + 10;
    /* Smaller text in a short window, down to the font's own 10 pixels. */
    int row = (GetScreenHeight() - y - 20) / (6 + n);
    row = row > 24 ? 24 : row < 12 ? 12 : row;
    const int font = row * 20 / 24;
    DrawRectangle(x - 6, y - 6, 420 * row / 24, (6 + n) * row + 20, (Color){8, 10, 16, 215});
    for (int i = 0; i < 6; i++) DrawText(line[i], x, y + i * row, font, RAYWHITE);
    for (int i = 0; i < n; i++) DrawText(keys[i], x, y + (6 + i) * row + 10, font, (Color){170, 180, 196, 255});
}

void view_legend(ColourMode mode)
{
    static const Color base[] = {{94, 170, 236, 255}, {176, 184, 196, 255}, {240, 128, 92, 255}, {160, 226, 226, 255}};
    static const char *names[] = {"default", "steel", "rubber", "ice"};
    const int width = 300, x = GetScreenWidth() - width - 12, y = TOP + 10;
    DrawRectangle(x - 6, y - 6, width + 12, 66, (Color){8, 10, 16, 215});
    if (mode == COLOUR_MATERIAL) {
        for (int i = 0; i < 4; i++) {
            DrawRectangle(x + (i % 2) * 150, y + (i / 2) * 28 + 2, 16, 16, base[i]);
            DrawText(names[i], x + (i % 2) * 150 + 24, y + (i / 2) * 28, 20, RAYWHITE);
        }
        return;
    }
    for (int i = 0; i < width; i++) {
        float t = (float)i / (float)(width - 1);
        DrawRectangle(x + i, y + 26, 1, 18, ramp(mode, t));
    }
    char top[32];
    if (mode == COLOUR_SPEED) snprintf(top, sizeof top, "%.0f+ m/s", (double)FAST);
    else snprintf(top, sizeof top, "%.0f N", (double)pressureScale);
    DrawText(mode == COLOUR_SPEED ? "speed  0" : "pressure  0", x, y, 20, RAYWHITE);
    DrawText(top, x + width - MeasureText(top, 20), y, 20, RAYWHITE);
}
