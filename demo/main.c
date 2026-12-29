/* raylib front end: a window, the mouse, and a few scenes. All physics is in pe. */
#include "pe.h"
#include "raylib.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WORLD_W 60.0f
#define WORLD_H 40.0f

static PeWorld w;
static Texture2D disc;
static float scale, offX, offY;
static int steel, rubber, ice;
static const char *sceneName;

static Vector2 to_screen(float x, float y)
{
    return (Vector2){offX + x * scale, offY + (WORLD_H - y) * scale};
}
static float rnd(float lo, float hi)
{
    return lo + (hi - lo) * (float)GetRandomValue(0, 1 << 20) / (float)(1 << 20);
}
static PeId put(float x, float y, float r, int material)
{
    PeBodyDef d = pe_body_def(x, y, r);
    d.material = (uint8_t)material;
    return pe_spawn(&w, &d);
}
static int any_material(void)
{
    int m[] = {0, 0, 0, steel, rubber, ice};
    return m[GetRandomValue(0, 5)];
}

/* ---- scenes ---- */

static void reset(const char *name)
{
    pe_init(&w, WORLD_W, WORLD_H);
    steel = pe_add_material(&w, (PeMaterial){0.4f, 0.1f, 6.0f});
    rubber = pe_add_material(&w, (PeMaterial){0.9f, 0.8f, 1.0f});
    ice = pe_add_material(&w, (PeMaterial){0.02f, 0.05f, 0.9f});
    sceneName = name;
}
static void block(int n, float x0, float y0, float width)
{
    int cols = (int)(width / 0.42f);
    for (int i = 0; i < n; i++)
        put(x0 + (float)(i % cols) * 0.42f + rnd(-0.01f, 0.01f), y0 + (float)(i / cols) * 0.42f,
            rnd(PE_MIN_RADIUS, PE_MAX_RADIUS), any_material());
}
static void scene_pile(void)
{
    reset("10,000 circles");
    block(10000, 0.3f, 0.3f, 59.5f);
}
static void scene_funnel(void)
{
    reset("Funnel and pegs");
    pe_add_segment(&w, 0, 36, 28.8f, 26, 0);
    pe_add_segment(&w, 60, 36, 31.2f, 26, 0);
    for (int row = 0; row < 7; row++)
        for (int i = 0; i < 24; i++) {
            float x = 6 + (float)i * 2.1f + (row % 2 ? 1.05f : 0), y = 21 - (float)row * 1.8f;
            pe_add_segment(&w, x - 0.15f, y, x + 0.15f, y, 0);
        }
    block(3000, 18, 32, 24);
}
static void scene_links(void)
{
    reset("Ropes, a bridge and springs");
    w.linearDamping = 0.1f;
    for (int k = 0; k < 6; k++) { /* hanging ropes with a heavy end */
        PeId prev = 0;
        float x = 4 + (float)k * 3.5f;
        for (int i = 0; i < 24; i++) {
            PeId b = put(x + 0.35f * (float)(i + 1), 36, i == 23 ? 0.2f : 0.12f, i == 23 ? steel : 0);
            pe_add_link(&w, &(PeLinkDef){.a = prev, .b = b, .anchorX = x, .anchorY = 36, .length = 0.35f});
            prev = b;
        }
    }
    PeId prev = 0; /* a bridge that breaks if you load it enough */
    for (int i = 0; i < 60; i++) {
        PeId b = put(30.4f + 0.4f * (float)i, 14, 0.19f, 0);
        pe_add_link(&w, &(PeLinkDef){.a = prev, .b = b, .anchorX = 30, .anchorY = 14, .length = 0.4f, .breakForce = 900});
        prev = b;
    }
    pe_add_link(&w, &(PeLinkDef){.b = prev, .anchorX = 54.4f, .anchorY = 14, .length = 0.4f, .breakForce = 900});
    for (int k = 0; k < 4; k++) { /* soft blobs: rings held open by springs */
        PeId ring[24];
        float cx = 34 + (float)k * 5.5f, cy = 24;
        for (int i = 0; i < 24; i++) {
            float a = (float)i * 6.2831853f / 24;
            ring[i] = put(cx + 1.5f * cosf(a), cy + 1.5f * sinf(a), 0.18f, rubber);
        }
        for (int i = 0; i < 24; i++) {
            pe_add_link(&w, &(PeLinkDef){.a = ring[i], .b = ring[(i + 1) % 24]});
            if (i < 12)
                pe_add_link(&w, &(PeLinkDef){.a = ring[i], .b = ring[i + 12], .kind = PE_LINK_SPRING, .hertz = 4, .damping = 0.3f});
        }
    }
}
static void scene_gas(void)
{
    reset("Zero gravity");
    w.gravityY = 0;
    w.angularDamping = 0;
    w.materials[0].friction = 0;
    w.materials[0].restitution = 1;
    for (int i = 0; i < 4000; i++) {
        PeBodyDef d = pe_body_def(0.5f + (float)(i % 80) * 0.74f, 0.5f + (float)(i / 80) * 0.79f, rnd(0.1f, 0.2f));
        d.vx = rnd(-6, 6);
        d.vy = rnd(-6, 6);
        pe_spawn(&w, &d);
    }
}
static void scene_empty(void)
{
    reset("Empty");
}
static void (*const scenes[])(void) = {scene_pile, scene_funnel, scene_links, scene_gas, scene_empty};

/* ---- drawing ---- */

static Texture2D make_disc(void)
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
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&t);
    SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
    return t;
}
static Color body_color(int slot, bool dim)
{
    static const Color base[] = {{94, 170, 236, 255}, {176, 184, 196, 255}, {240, 128, 92, 255}, {160, 226, 226, 255}};
    Color c = base[w.material[slot] < 4 ? w.material[slot] : 0];
    if (dim) c = (Color){(unsigned char)(c.r * 6 / 10), (unsigned char)(c.g * 6 / 10), (unsigned char)(c.b * 6 / 10), 255};
    return c;
}
static void draw_world(void)
{
    DrawRectangleLinesEx((Rectangle){offX, offY, WORLD_W * scale, WORLD_H * scale}, 2, (Color){90, 100, 120, 255});
    for (int i = 0; i < w.segmentCount; i++)
        if (w.segment[i].active)
            DrawLineEx(to_screen(w.segment[i].ax, w.segment[i].ay), to_screen(w.segment[i].bx, w.segment[i].by), 3, (Color){210, 215, 225, 255});
    for (int i = 0; i < w.linkSlots; i++) {
        const PeLink *l = &w.link[i];
        if (!l->active) continue;
        const PeBody *a = &w.body[l->a], *b = &w.body[l->b];
        DrawLineEx(to_screen(a->x + l->ox, a->y + l->oy), to_screen(b->x, b->y), 1.5f, (Color){230, 200, 110, 255});
    }
    for (int i = 0; i < w.slotCount; i++) {
        PeId id = pe_id_at(&w, i);
        if (!id) continue;
        const PeBody *b = &w.body[i];
        Vector2 p = to_screen(b->x, b->y);
        float r = b->radius * scale;
        DrawTexturePro(disc, (Rectangle){0, 0, 64, 64}, (Rectangle){p.x, p.y, 2 * r, 2 * r}, (Vector2){r, r},
                       -w.angle[i] * RAD2DEG, body_color(i, pe_is_asleep(&w, id)));
    }
}

/* ---- main ---- */

int main(int argc, char **argv)
{
    /* --shot SCENE FRAMES FILE: run a scene, save a picture and quit. */
    bool shot = argc == 5 && strcmp(argv[1], "--shot") == 0;
    int scene = shot ? atoi(argv[2]) % 5 : 0, shotFrames = shot ? atoi(argv[3]) : 0;

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(1500, 1040, "pe");
    disc = make_disc();
    scenes[scene]();

    float owed = 0, avgMs = 0;
    bool paused = false;
    int frame = 0;
    while (!WindowShouldClose()) {
        scale = fminf((float)GetScreenWidth() / WORLD_W, (float)(GetScreenHeight() - 40) / WORLD_H);
        offX = ((float)GetScreenWidth() - WORLD_W * scale) / 2;
        offY = 40;
        Vector2 m = GetMousePosition();
        float mx = (m.x - offX) / scale, my = WORLD_H - (m.y - offY) / scale;

        for (int k = 0; k < 5; k++)
            if (IsKeyPressed(KEY_ONE + k)) scenes[k]();
        if (IsKeyPressed(KEY_SPACE)) paused = !paused;
        if (IsKeyPressed(KEY_S)) w.sleeping = !w.sleeping;
        if (IsKeyPressed(KEY_E)) pe_explode(&w, mx, my, 6, 22);
        if (IsKeyDown(KEY_X)) pe_destroy(&w, pe_pick(&w, mx, my));

        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            PeId id = pe_pick(&w, mx, my);
            if (id) pe_drag_begin(&w, id, mx, my);
        }
        if (w.drag.active) pe_drag_move(&w, mx, my);
        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) pe_drag_end(&w);
        if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) && mx > 0.5f && mx < WORLD_W - 0.5f && my > 0.5f && my < WORLD_H - 0.5f)
            for (int i = 0; i < 4; i++)
                put(mx + rnd(-0.5f, 0.5f), my + rnd(-0.5f, 0.5f), rnd(PE_MIN_RADIUS, PE_MAX_RADIUS), any_material());

        /* Fixed steps. After a stall the simulation slows down instead of
         * trying to catch up, which would only make the stall worse. */
        owed = fminf(owed + GetFrameTime(), 3 * PE_DT);
        if (shot) owed = PE_DT;
        for (; owed >= PE_DT * 0.999f; owed -= PE_DT)
            if (!paused) {
                pe_step(&w);
                avgMs += (w.stats.totalMs - avgMs) * 0.05f;
            }

        BeginDrawing();
        ClearBackground((Color){18, 21, 28, 255});
        draw_world();
        char text[256];
        snprintf(text, sizeof text, "%s   %d circles, %d awake   %d contacts   step %.2f ms   %d fps%s%s", sceneName,
                 w.bodyCount, w.awakeCount, w.stats.contacts, (double)avgMs, GetFPS(), w.sleeping ? "" : "   sleeping off",
                 paused ? "   paused" : "");
        DrawText(text, 10, 4, 18, RAYWHITE);
        DrawText("1-5 scenes   left: drag and throw   right: spawn   E explode   X delete   S sleeping   space pause", 10, 24, 10, GRAY);
        EndDrawing();
        if (shot && ++frame >= shotFrames) {
            TakeScreenshot(argv[4]);
            break;
        }
    }
    UnloadTexture(disc);
    CloseWindow();
    return 0;
}
