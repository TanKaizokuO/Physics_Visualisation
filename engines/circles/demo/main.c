/* raylib front end: a window, the mouse, and a few scenes. All physics is in pe.
 * This file turns input into calls; see pe_demo.h for the other files. */
#include "pe_demo.h"
#include "raylib.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static PeWorld w;
static Controls controls;

static void load(int scene)
{
    /* A fixed seed: every scene starts the same way each time it is loaded. */
    SceneConfig cfg = scene_native(1);
    scene_load(&w, scene, &cfg);
    controls_scene(&controls, &w);
    track_reset();
}

static void step(float *avgMs)
{
    track_before_step(&w);
    pe_step(&w);
    track_after_step(&w);
    *avgMs += (w.stats.totalMs - *avgMs) * 0.05f;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--selftest") == 0) return selftest();

    /* --shot SCENE FRAMES FILE [material|speed|pressure] [nohelp] [rope|wall|eraser]:
     * run a scene, save a picture and quit. */
    bool shot = argc >= 5 && strcmp(argv[1], "--shot") == 0;
    int scene = shot ? atoi(argv[2]) % SCENE_COUNT : 0, shotFrames = shot ? atoi(argv[3]) : 0;
    ColourMode mode = COLOUR_MATERIAL;
    bool help = true;
    for (int i = 5; shot && i < argc; i++) {
        if (strcmp(argv[i], "speed") == 0) mode = COLOUR_SPEED;
        if (strcmp(argv[i], "pressure") == 0) mode = COLOUR_PRESSURE;
        if (strcmp(argv[i], "nohelp") == 0) help = false;
        if (strcmp(argv[i], "wall") == 0) controls.tool = TOOL_WALL;
        if (strcmp(argv[i], "rope") == 0) controls.tool = TOOL_ROPE;
        if (strcmp(argv[i], "eraser") == 0) controls.tool = TOOL_ERASE;
    }

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(1500, 1040, "pe");
    view_init();
    load(scene);

    static const float speeds[] = {1.0f, 0.25f, 0.1f};
    float owed = 0, avgMs = 0;
    int frame = 0, slow = 0;
    bool paused = false;
    while (!WindowShouldClose()) {
        view_layout();
        Vector2 m = GetMousePosition();
        float mx, my, dt = GetFrameTime();
        view_to_world(m.x, m.y, &mx, &my);

        for (int k = 0; k < SCENE_COUNT; k++)
            if (IsKeyPressed(KEY_ONE + k)) load(k);
        if (IsKeyPressed(KEY_SPACE)) {
            paused = !paused;
            if (!paused) { /* carry on from the picture that is on screen */
                track_before_step(&w);
                owed = 0;
            }
        }
        if (IsKeyPressed(KEY_S)) w.sleeping = !w.sleeping;
        if (IsKeyPressed(KEY_E)) pe_explode(&w, mx, my, 6, 22);
        if (IsKeyDown(KEY_X)) pe_destroy(&w, pe_pick(&w, mx, my));
        if (IsKeyPressed(KEY_H)) help = !help;
        if (IsKeyPressed(KEY_C)) mode = (ColourMode)((mode + 1) % COLOUR_COUNT);
        if (IsKeyPressed(KEY_Z)) slow = (slow + 1) % 3;

        if (IsKeyPressed(KEY_Q)) tool_select(&controls, &w, TOOL_HAND);
        if (IsKeyPressed(KEY_W)) tool_select(&controls, &w, TOOL_WALL);
        if (IsKeyPressed(KEY_R)) tool_select(&controls, &w, TOOL_ROPE);
        if (IsKeyPressed(KEY_D)) tool_select(&controls, &w, TOOL_ERASE);

        /* Held arrows change gravity smoothly: 90 degrees or 10 m/s2 a second. */
        float turn = (float)(IsKeyDown(KEY_RIGHT) - IsKeyDown(KEY_LEFT));
        float push = (float)(IsKeyDown(KEY_UP) - IsKeyDown(KEY_DOWN));
        if (turn != 0 || push != 0) gravity_change(&controls, &w, turn * 1.5708f * dt, push * 10 * dt);
        if (IsKeyPressed(KEY_G)) gravity_reset(&controls, &w);

        if (IsKeyPressed(KEY_LEFT_BRACKET)) material_change(&controls, &w, -0.1f, 0);
        if (IsKeyPressed(KEY_RIGHT_BRACKET)) material_change(&controls, &w, 0.1f, 0);
        if (IsKeyPressed(KEY_COMMA)) material_change(&controls, &w, 0, -0.1f);
        if (IsKeyPressed(KEY_PERIOD)) material_change(&controls, &w, 0, 0.1f);
        if (IsKeyPressed(KEY_M)) material_reset(&controls, &w);

        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) tool_press(&controls, &w, mx, my);
        tool_move(&controls, &w, mx, my);
        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT))
            tool_release(&controls, &w, IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT));
        if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) spawn_burst(&w, mx, my);

        /* Fixed steps. After a stall the simulation slows down instead of
         * trying to catch up, which would only make the stall worse. */
        if (!paused) {
            owed = fminf(owed + dt * speeds[slow], 3 * PE_DT);
            if (shot) owed = PE_DT;
            for (; owed >= PE_DT * 0.999f; owed -= PE_DT) step(&avgMs);
        } else if (IsKeyPressed(KEY_N)) {
            step(&avgMs);
        }
        /* The screen is faster than the physics: draw part way into the last
         * step, by the time not yet simulated. */
        float alpha = paused || shot ? 1 : fminf(fmaxf(owed / PE_DT, 0), 1);

        BeginDrawing();
        ClearBackground((Color){18, 21, 28, 255});
        view_world(&w, mode, alpha);
        view_cursor(&w, &controls, mx, my);
        char text[256];
        snprintf(text, sizeof text, "%s   %d circles, %d awake   %d contacts   step %.2f ms   %d fps%s%s", scene_name(),
                 w.bodyCount, w.awakeCount, w.stats.contacts, (double)avgMs, GetFPS(), help ? "" : "   H: help",
                 paused ? "   PAUSED (N steps)" : "");
        DrawText(text, 10, 10, 20, RAYWHITE);
        if (help) view_help(&w, &controls, mode, speeds[slow]);
        view_legend(mode);
        EndDrawing();
        if (shot && ++frame >= shotFrames) {
            TakeScreenshot(argv[4]);
            break;
        }
    }
    view_close();
    CloseWindow();
    return 0;
}
