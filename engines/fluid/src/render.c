#include "render.h"
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <stdio.h>

#define FIELD_DIV  2                       // the water field is at half resolution
#define BLOB_R     (2.0f * DX * PPM)       // wide enough that the lattice does not show
#define FOAM_SPEED 6.0f                    // m/s that counts as fully fast
#define WALL_COLOR (Color){ 150, 140, 128, 255 }

static Color ramp[256];
static Texture2D dot, blob;
static RenderTexture2D field;              // r: water, g: water * speed, b: wall
static Shader water;
static bool water_ok;

// Turns the summed blobs into a surface. Distances are in screen pixels.
static const char *water_fs =
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "out vec4 finalColor;\n"
    "uniform sampler2D texture0;\n"
    "const vec2 px = 1.0 / vec2(1280.0, 720.0);\n"
    "const float T = 0.55;\n"               // surface level; a lone particle peaks at 1

    // Walls count as filled here, so water touching them gets no surface rim.
    "float cover(vec2 uv) {\n"
    "    vec4 s = texture(texture0, uv);\n"
    "    return smoothstep(0.2, 1.8, s.r + 2.0 * s.b);\n"
    "}\n"
    "void main() {\n"
    "    vec2 uv = fragTexCoord;\n"
    // The outermost pixels repeat their neighbors, closing the thin gap that
    // opens where surface particles stand off the glass.
    "    vec4 s = texture(texture0, clamp(uv, 5.0 * px, 1.0 - 5.0 * px));\n"
    // Next to a wall the level is easier to reach, so water sits against it.
    "    float f = s.r + min(4.0 * s.r, s.b);\n"
    "    float aa = 0.75 * fwidth(f) + 0.01;\n"
    "    float alpha = smoothstep(T - aa, T + aa, f);\n"
    "    if (alpha <= 0.0) discard;\n"
    // depth: how much water surrounds this pixel. up: how much lies above it.
    "    float depth = 0.0, up = 0.0;\n"
    // Three rings, each turned a little, so the shading has no visible steps.
    "    for (int i = 0; i < 24; i++) {\n"
    "        float ring = float(i % 3);\n"
    "        float a = 0.785398 * (float(i / 3) + ring / 3.0);\n"
    "        float c = cover(uv + (8.0 + 11.0 * ring) * vec2(cos(a), sin(a)) * px);\n"
    "        depth += c;\n"
    "        up += max(sin(a), 0.0) * c;\n"
    "    }\n"
    "    depth /= 24.0;\n"
    "    up /= 7.6;\n"
    "    float total = s.r + 2.0 * s.b;\n"
    "    vec3 col = mix(vec3(0.20, 0.62, 0.86), vec3(0.05, 0.27, 0.55), smoothstep(0.35, 0.98, depth));\n"
    "    col = mix(col, vec3(0.30, 0.72, 0.90), 0.35 * (1.0 - smoothstep(0.1, 0.9, up)));\n"
    "    float rim = 1.0 - smoothstep(T, T + 0.85, total);\n"
    "    col = mix(col, vec3(0.66, 0.90, 1.00), 0.85 * rim);\n"
    "    float speed = s.g / max(s.r, 0.001);\n"
    "    float foam = smoothstep(0.42, 0.90, speed) * (1.0 - 0.9 * smoothstep(0.55, 0.95, depth));\n"
    "    col = mix(col, vec3(0.94, 0.98, 1.00), 0.9 * foam);\n"
    "    finalColor = vec4(col, alpha);\n"
    "}\n";

static void make_ramp(void) {
    const float stop[4][3] = { { 28, 86, 168 }, { 40, 144, 214 }, { 120, 205, 236 }, { 245, 252, 255 } };
    for (int i = 0; i < 256; i++) {
        float t = (float)i / 255.0f * 3.0f;
        int k = t >= 3 ? 2 : (int)t;
        t -= (float)k;
        unsigned char c[3];
        for (int j = 0; j < 3; j++) c[j] = (unsigned char)(stop[k][j] + t * (stop[k + 1][j] - stop[k][j]));
        ramp[i] = (Color){ c[0], c[1], c[2], 255 };
    }
}

static Texture2D make_dot(void) {
    Image img = GenImageColor(32, 32, BLANK);
    ImageDrawCircle(&img, 16, 16, 14, WHITE);
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&t);
    SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
    return t;
}

// White with a smooth falloff in alpha; additive blending sums it into the field.
static Texture2D make_blob(void) {
    Image img = GenImageColor(64, 64, BLANK);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            float u = ((float)x - 31.5f) / 32.0f, v = ((float)y - 31.5f) / 32.0f;
            float k = 1.0f - u * u - v * v;
            k = k > 0 ? k * k * k : 0;
            ImageDrawPixel(&img, x, y, (Color){ 255, 255, 255, (unsigned char)(k * 255.0f + 0.5f) });
        }
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&t);
    SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(t, TEXTURE_WRAP_CLAMP);
    return t;
}

static inline void quad(float x, float y, float r, Color c) {
    rlColor4ub(c.r, c.g, c.b, c.a);
    rlTexCoord2f(0, 0); rlVertex2f(x - r, y - r);
    rlTexCoord2f(0, 1); rlVertex2f(x - r, y + r);
    rlTexCoord2f(1, 1); rlVertex2f(x + r, y + r);
    rlTexCoord2f(1, 0); rlVertex2f(x + r, y - r);
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// The draw_ and splat_ helpers add quads inside an open rlBegin with a texture bound.
static void draw_fluid_dots(const Fluid *f, bool by_pressure) {
    const float r = 0.62f * DX * PPM;
    for (int i = 0; i < f->nf; i++) {
        rlCheckRenderBatchLimit(4);
        float v = by_pressure ? f->s[i] / 0.006f
                              : sqrtf(f->vx[i] * f->vx[i] + f->vy[i] * f->vy[i]) / 6.0f;
        quad(f->x[i] * PPM, WIN_H - f->y[i] * PPM, r, ramp[(int)(clamp01(v) * 255)]);
    }
}

// Dots of one color for the particles in slots [first, first + count).
static void draw_solid_dots(const Fluid *f, int first, int count, Color c) {
    const float r = 0.62f * DX * PPM;
    for (int i = first; i < first + count; i++) {
        rlCheckRenderBatchLimit(4);
        quad(f->x[i] * PPM, WIN_H - f->y[i] * PPM, r, c);
    }
}

static inline void splat(float x, float y, Color c) {   // x, y in screen pixels
    const float k = 1.0f / FIELD_DIV;
    rlCheckRenderBatchLimit(4);
    quad(x * k, y * k, BLOB_R * k, c);
}

// Particles close to a tank side are also mirrored across it, so the water
// meets the glass flat, with no gap and no surface rim.
static void splat_fluid(const Fluid *f) {
    const float right = TANK_W * PPM, top = WIN_H - TANK_H * PPM, floor_y = WIN_H;
    for (int i = 0; i < f->nf; i++) {
        float x = f->x[i] * PPM, y = WIN_H - f->y[i] * PPM;
        float v = sqrtf(f->vx[i] * f->vx[i] + f->vy[i] * f->vy[i]) / FOAM_SPEED;
        Color c = { 255, (unsigned char)(clamp01(v) * 255), 0, 255 };
        splat(x, y, c);
        float mx = x < BLOB_R ? -x : x > right - BLOB_R ? 2 * right - x : x;
        float my = y > floor_y - BLOB_R ? 2 * floor_y - y : y < top + BLOB_R ? 2 * top - y : y;
        if (mx != x) splat(mx, y, c);
        if (my != y) splat(x, my, c);
        if (mx != x && my != y) splat(mx, my, c);
    }
}

static void splat_solid(const Fluid *f, int first, int count) {
    for (int i = first; i < first + count; i++)
        splat(f->x[i] * PPM, WIN_H - f->y[i] * PPM, (Color){ 0, 0, 255, 255 });
}

// Bodies: a flat fill with their particles on top, orange if they float, dark red if
// they sink.
static void draw_bodies(const Fluid *f) {
    for (int i = 0; i < f->nbody; i++) {
        const Body *b = &f->body[i];
        Color c = b->density < 1 ? (Color){ 176, 112, 40, 255 } : (Color){ 112, 40, 36, 255 };
        Vector2 at = { b->x * PPM, WIN_H - b->y * PPM };
        float w = 2 * b->hw * PPM, h = 2 * b->hh * PPM;
        if (b->round) DrawCircleV(at, b->hw * PPM, c);
        else DrawRectanglePro((Rectangle){ at.x, at.y, w, h }, (Vector2){ w / 2, h / 2 }, -b->angle * RAD2DEG, c);
    }
    rlSetTexture(dot.id);
    rlBegin(RL_QUADS);
    for (int k = 0; k < f->nbp; k++) {
        rlCheckRenderBatchLimit(4);
        Color c = f->body[f->bp_body[k]].density < 1 ? (Color){ 240, 176, 72, 255 } : (Color){ 196, 72, 56, 255 };
        quad(f->x[BODY0 + k] * PPM, WIN_H - f->y[BODY0 + k] * PPM, 0.62f * DX * PPM, c);
    }
    rlEnd();
    rlSetTexture(0);
}

// All dots share one texture, so the whole fluid goes out in one or two batches.
static void draw_dots(const Fluid *f, bool by_pressure) {
    rlSetTexture(dot.id);
    rlBegin(RL_QUADS);
    draw_fluid_dots(f, by_pressure);
    draw_solid_dots(f, MAX_FLUID, f->nw, WALL_COLOR);
    rlEnd();
    rlSetTexture(0);
}

static void draw_water(const Fluid *f) {
    BeginTextureMode(field);
    ClearBackground(BLANK);
    BeginBlendMode(BLEND_ADDITIVE);
    rlSetTexture(blob.id);
    rlBegin(RL_QUADS);
    splat_fluid(f);
    splat_solid(f, MAX_FLUID, f->nw);
    splat_solid(f, BODY0, f->nbp);
    rlEnd();
    rlSetTexture(0);
    EndBlendMode();
    EndTextureMode();

    // Render textures are stored bottom up, hence the negative source height.
    BeginShaderMode(water);
    DrawTexturePro(field.texture,
                   (Rectangle){ 0, 0, (float)field.texture.width, -(float)field.texture.height },
                   (Rectangle){ 0, 0, WIN_W, WIN_H }, (Vector2){ 0, 0 }, 0, WHITE);
    EndShaderMode();

    // Walls go on top, unblurred.
    rlSetTexture(dot.id);
    rlBegin(RL_QUADS);
    draw_solid_dots(f, MAX_FLUID, f->nw, WALL_COLOR);
    rlEnd();
    rlSetTexture(0);
}

// A half float target, because 8 bits would clip the sum of overlapping blobs.
static bool init_water(void) {
    const int w = WIN_W / FIELD_DIV, h = WIN_H / FIELD_DIV;
    const int format = PIXELFORMAT_UNCOMPRESSED_R16G16B16A16;
    water = LoadShaderFromMemory(NULL, water_fs);
    // raylib hands back the default shader when compiling fails.
    if (water.id == 0 || water.id == rlGetShaderIdDefault()) return false;

    field.texture = (Texture2D){ rlLoadTexture(NULL, w, h, format, 1), w, h, 1, format };
    field.id = rlLoadFramebuffer();
    if (field.id == 0 || field.texture.id == 0) return false;
    rlFramebufferAttach(field.id, field.texture.id, RL_ATTACHMENT_COLOR_CHANNEL0,
                        RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(field.id)) return false;
    SetTextureFilter(field.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(field.texture, TEXTURE_WRAP_CLAMP);
    blob = make_blob();
    return blob.id != 0;
}

void render_init(void) {
    make_ramp();
    dot = make_dot();
    water_ok = init_water();
    if (!water_ok) fprintf(stderr, "water view unavailable, showing dots\n");
}

void render_fluid(const Fluid *f, View view, bool by_pressure) {
    if (view == VIEW_WATER && water_ok) draw_water(f);
    else draw_dots(f, by_pressure);
    if (f->nbody) draw_bodies(f);
}

void render_shutdown(void) {
    if (blob.id) UnloadTexture(blob);
    if (field.texture.id) rlUnloadTexture(field.texture.id);
    if (field.id) rlUnloadFramebuffer(field.id);
    if (water.id) UnloadShader(water);       // leaves the default shader alone
    UnloadTexture(dot);
}
