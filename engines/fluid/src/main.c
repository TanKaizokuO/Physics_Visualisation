// Window, input and drawing. All physics lives behind fluid.h.
#include "fluid.h"
#include "render.h"
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PHYSICS_BUDGET 0.014              // seconds of physics allowed per frame

typedef enum { MODE_POUR, MODE_PUSH, MODE_STIR, MODE_WALL, MODE_ERASE, MODE_BOX, MODE_BALL, MODE_GRAB, MODE_COUNT } Mode;
static const char *const mode_names[MODE_COUNT] = { "pour", "push", "stir", "draw wall", "erase wall",
                                                 "place box", "place ball", "grab body" };

typedef struct {
    Mode  mode;
    float brush;                          // metres
    float tilt;                           // gravity direction, degrees from down
    float slow;                           // 1 = real time
    bool  paused, by_pressure, help;
    View  view;
    Scene scene;
} App;

static float Clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static void restart(Fluid *f, App *a, Scene s) {
    a->scene = s;
    scene_load(f, s);
}

static void handle_keys(Fluid *f, App *a) {
    for (int m = 0; m < MODE_COUNT; m++) if (IsKeyPressed(KEY_ONE + m)) a->mode = (Mode)m;
    if (IsKeyPressed(KEY_D)) restart(f, a, SCENE_DAM);
    if (IsKeyPressed(KEY_F)) restart(f, a, SCENE_DROP);
    if (IsKeyPressed(KEY_G)) restart(f, a, SCENE_FLOAT);
    if (IsKeyPressed(KEY_X)) {
        Vector2 m = GetMousePosition();
        body_remove(f, body_at(f, m.x / PPM, (WIN_H - m.y) / PPM));
    }
    if (IsKeyPressed(KEY_R)) restart(f, a, a->scene);
    if (IsKeyPressed(KEY_C)) fluid_clear(f);
    if (IsKeyPressed(KEY_SPACE)) a->paused = !a->paused;
    if (IsKeyPressed(KEY_P)) a->by_pressure = !a->by_pressure;
    if (IsKeyPressed(KEY_H)) a->help = !a->help;
    if (IsKeyPressed(KEY_V)) a->view = (View)((a->view + 1) % VIEW_COUNT);
    if (IsKeyPressed(KEY_S)) a->slow = a->slow > 0.3f ? a->slow * 0.5f : 1.0f;
    if (IsKeyDown(KEY_LEFT))  a->tilt = fmaxf(a->tilt - 1.0f, -60);
    if (IsKeyDown(KEY_RIGHT)) a->tilt = fminf(a->tilt + 1.0f, 60);
    if (IsKeyPressed(KEY_DOWN)) a->tilt = 0;
    if (IsKeyPressed(KEY_EQUAL)) f->alpha = fminf(f->alpha * 1.5f, 0.5f);
    if (IsKeyPressed(KEY_MINUS)) f->alpha = fmaxf(f->alpha / 1.5f, 0.01f);
    a->brush = Clampf(a->brush + 0.04f * GetMouseWheelMove(), 0.12f, 1.0f);
    f->gx = GRAVITY * sinf(a->tilt * DEG2RAD);
    f->gy = -GRAVITY * cosf(a->tilt * DEG2RAD);
}

// A click places a body sized by the brush (Shift makes it heavy); grabbing lasts
// as long as the button is held.
static void handle_bodies(Fluid *f, const App *a, float x, float y) {
    bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    float density = shift ? 2.0f : 0.5f;
    if (click && a->mode == MODE_BOX) body_add_box(f, x, y, 1.6f * a->brush, 1.6f * a->brush, 0, density);
    if (click && a->mode == MODE_BALL) body_add_ball(f, x, y, 0.8f * a->brush, density);
    if (a->mode != MODE_GRAB || !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) body_release(f);
    else if (click) body_grab(f, x, y);
    else body_drag(f, x, y);
}

// Left button uses the selected tool. Right button always stirs.
static void handle_mouse(Fluid *f, const App *a) {
    Vector2 m = GetMousePosition(), d = GetMouseDelta();
    float dt = fmaxf(GetFrameTime(), 1e-3f);
    float x = m.x / PPM, y = (WIN_H - m.y) / PPM;
    handle_bodies(f, a, x, y);
    f->tool = TOOL_NONE;
    f->tool_x = x; f->tool_y = y; f->tool_r = a->brush;
    f->tool_vx = d.x / PPM / dt; f->tool_vy = -d.y / PPM / dt;
    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) { f->tool = TOOL_STIR; return; }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return;
    switch (a->mode) {
    case MODE_POUR:  if (!a->paused) pour(f, x, y, a->brush); break;
    case MODE_PUSH:  f->tool = TOOL_PUSH; break;
    case MODE_STIR:  f->tool = TOOL_STIR; break;
    case MODE_WALL:  wall_paint(f, x, y, a->brush); break;
    case MODE_ERASE: wall_erase(f, x, y, a->brush); break;
    default: break;
    }
}

int main(int argc, char **argv) {
    App a = { .mode = MODE_POUR, .brush = 0.24f, .slow = 1, .help = true, .view = VIEW_WATER };
    const char *shot = NULL;              // --shot file.png seconds: save a frame and quit
    double shot_at = 0;
    int threads = THREADS_DEFAULT;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "drop")) a.scene = SCENE_DROP;
        else if (!strcmp(argv[i], "dam")) a.scene = SCENE_DAM;
        else if (!strcmp(argv[i], "float")) a.scene = SCENE_FLOAT;
        else if (!strcmp(argv[i], "--threads") && i + 1 < argc) threads = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shot") && i + 2 < argc) { shot = argv[++i]; shot_at = atof(argv[++i]); }
        else { fprintf(stderr, "usage: %s [dam|drop|float] [--threads N] [--shot file.png seconds]\n", argv[0]); return 2; }
    }

    Fluid *f = fluid_create();
    if (!f) { fprintf(stderr, "out of memory\n"); return 1; }
    f->can_sleep = true;
    fluid_set_threads(f, threads);
    scene_load(f, a.scene);

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_MSAA_4X_HINT);
    InitWindow(WIN_W, WIN_H, "2D fluid (SPH)");
    if (!IsWindowReady()) { fprintf(stderr, "could not open a window\n"); return 1; }
    SetTargetFPS(60);
    render_init();

    double owed = 0, phys_ms = 0, draw_ms = 0, speed = 1;
    while (!WindowShouldClose()) {
        handle_keys(f, &a);
        handle_mouse(f, &a);

        // Fixed timestep. If physics cannot keep up, most of the backlog is dropped and
        // the fluid runs in slow motion rather than spiralling.
        double t0 = GetTime();
        double frame = fmin(GetFrameTime(), 1.0 / 30);
        int want = 0, done = 0;
        if (!a.paused) {
            owed += frame * a.slow;
            want = (int)(owed / DT);
        } else if (IsKeyPressed(KEY_PERIOD)) {
            want = STEPS_PER_FRAME / 8;
        }
        while (done < want && ((done & 7) || GetTime() - t0 < PHYSICS_BUDGET)) { fluid_step(f); done++; }
        // At most one frame of backlog is kept, enough to absorb a brief stall.
        if (!a.paused) owed = fmin(owed - done * (double)DT, 1.0 / 60);
        double t1 = GetTime();
        if (done) phys_ms += 0.05 * ((t1 - t0) * 1e3 - phys_ms);
        if (want) speed += 0.05 * ((double)done / want - speed);

        BeginDrawing();
        ClearBackground((Color){ 14, 18, 26, 255 });
        render_fluid(f, a.view, a.by_pressure);
        DrawCircleLinesV(GetMousePosition(), a.brush * PPM, (Color){ 255, 255, 255, 110 });
        DrawText(TextFormat("%s   %d / %d particles   physics %.1f ms   draw %.1f ms   %d fps%s",
                            mode_names[a.mode], f->nf, MAX_FLUID, phys_ms, draw_ms, GetFPS(),
                            a.paused ? "   PAUSED" : f->asleep ? "   asleep" : speed < 0.95 ? "   SLOWED: physics over budget" : ""),
                 12, 10, 20, RAYWHITE);
        if (a.help) {
            DrawText("1 pour 2 push 3 stir 4 draw wall 5 erase wall 6 box 7 ball (shift heavy) 8 grab   X remove body   right-drag stir   wheel brush size", 12, 38, 16, LIGHTGRAY);
            DrawText("D dam  F drop  G float  R restart  C clear  space pause  . step  S slow motion  V water/dots  P pressure colors (dots)  H hide help", 12, 58, 16, LIGHTGRAY);
            DrawText(TextFormat("left/right tilt gravity (%.0f deg)  down reset   -/= viscosity (%.3f)", a.tilt, f->alpha), 12, 78, 16, LIGHTGRAY);
        }
        rlDrawRenderBatchActive();
        draw_ms += 0.05 * ((GetTime() - t1) * 1e3 - draw_ms);
        if (shot && (double)f->steps * DT >= shot_at) {
            Image img = LoadImageFromScreen();
            ExportImage(img, shot);
            UnloadImage(img);
            printf("physics %.2f ms/frame, draw %.2f ms/frame, speed %.2f\n", phys_ms, draw_ms, speed);
            break;
        }
        EndDrawing();
    }
    render_shutdown();
    CloseWindow();
    fluid_destroy(f);
    return 0;
}
