/* info_reader.h: reads and checks a demo's demo_info() JSON (shared/demo.h,
 * SPEC 5.3) into fixed-size structs. Used by the interface test, the native
 * viewer and the benchmark. Header only; no allocation.
 *
 *     static DemoInfo info;
 *     int problems = info_read(demo_info(), &info, report, NULL);
 *
 * Every rule broken is passed to `report` as one line of text (or ignored if
 * report is NULL), and counted in the return value. Whatever could be read is
 * still filled in, so a viewer can show a demo with a slightly wrong info.
 * A return of -1 means the text is not JSON at all; nothing is filled in. */
#ifndef INFO_READER_H
#define INFO_READER_H

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "demo.h"
#include "json_mini.h"

#if defined(__GNUC__)
#define INFO_UNUSED __attribute__((unused))
#define INFO_PRINTF(a, b) __attribute__((format(printf, a, b)))
#else
#define INFO_UNUSED
#define INFO_PRINTF(a, b)
#endif

#define INFO_MAX_TOKENS  4096
#define INFO_MAX_SCENES  32
#define INFO_MAX_PARAMS  48
#define INFO_MAX_OPTIONS 16
#define INFO_MAX_TOOLS   16
#define INFO_MAX_ACTIONS 16

enum { INFO_RANGE = 0, INFO_CHOICE = 1, INFO_TOGGLE = 2 };

typedef struct InfoParam {
    int    id;
    int    kind;          /* INFO_RANGE, INFO_CHOICE, INFO_TOGGLE                */
    char   name[64];
    char   unit[16];
    double min, max, step, def;  /* choices and toggles get 0..n-1 (or 0..1), step 1 */
    int    restart;       /* 1: applied by the next demo_init                    */
    int    has_touch;
    double touch;
    int    option_count;
    char   options[INFO_MAX_OPTIONS][48];
} InfoParam;

typedef struct InfoNamed {
    int  id;
    char name[64];
    char hint[160];
} InfoNamed;

typedef struct InfoMetric {
    char name[48];
    char unit[16];
} InfoMetric;

typedef struct DemoInfo {
    int        abi;
    char       id[32];
    char       name[64];
    char       summary[256];
    char       hint[160];
    double     world[4];   /* x0, y0, x1, y1 */
    int        scene_count;
    InfoNamed  scenes[INFO_MAX_SCENES];
    int        param_count;
    InfoParam  params[INFO_MAX_PARAMS];
    int        tool_param; /* parameter id, or -1                         */
    int        tool_count;
    InfoNamed  tools[INFO_MAX_TOOLS];
    int        action_count;
    InfoNamed  actions[INFO_MAX_ACTIONS];
    int        metric_count;
    InfoMetric metrics[DEMO_MAX_METRICS];
} DemoInfo;

typedef void (*InfoReport)(const char *msg, void *ctx);

typedef struct InfoCtx {
    const char *js;
    JmTok      *t;
    InfoReport  report;
    void       *ctx;
    int         problems;
} InfoCtx;

static INFO_UNUSED INFO_PRINTF(2, 3) void info__bad(InfoCtx *c, const char *fmt, ...)
{
    c->problems++;
    if (!c->report) return;
    char msg[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    c->report(msg, c->ctx);
}

/* Required or optional members, with a type check. Return the token or -1. */
static INFO_UNUSED int info__member(InfoCtx *c, int obj, const char *key, JmType type, int required, const char *where)
{
    int v = jm_find(c->js, c->t, obj, key);
    if (v < 0) {
        if (required) info__bad(c, "%s: \"%s\" is missing", where, key);
        return -1;
    }
    int ok = c->t[v].type == type || (type == JM_TRUE && c->t[v].type == JM_FALSE);
    if (!ok) {
        info__bad(c, "%s: \"%s\" must be %s, not %s", where, key,
                  type == JM_TRUE ? "true or false" : jm_type_name(type), jm_type_name(c->t[v].type));
        return -1;
    }
    return v;
}

static INFO_UNUSED int info__string(InfoCtx *c, int obj, const char *key, char *buf, size_t n, int required,
                        int nonempty, const char *where)
{
    if (buf && n) buf[0] = '\0';
    int v = info__member(c, obj, key, JM_STRING, required, where);
    if (v < 0) return 0;
    int len = jm_string(c->js, c->t, v, buf, n);
    if (nonempty && len <= 0) {
        info__bad(c, "%s: \"%s\" must not be empty", where, key);
        return 0;
    }
    return 1;
}

static INFO_UNUSED int info__number(InfoCtx *c, int obj, const char *key, double *out, int required, const char *where)
{
    int v = info__member(c, obj, key, JM_NUMBER, required, where);
    if (v < 0) return 0;
    double d = 0.0;
    if (!jm_number(c->js, c->t, v, &d) || !isfinite(d)) {
        info__bad(c, "%s: \"%s\" is not a finite number", where, key);
        return 0;
    }
    *out = d;
    return 1;
}

static INFO_UNUSED int info__whole(double v) { return isfinite(v) && v == floor(v) && fabs(v) < 2147483647.0; }

static INFO_UNUSED int info__int(InfoCtx *c, int obj, const char *key, int *out, int required, const char *where)
{
    double d = 0.0;
    if (!info__number(c, obj, key, &d, required, where)) return 0;
    if (!info__whole(d)) {
        info__bad(c, "%s: \"%s\" must be a whole number, not %g", where, key, d);
        return 0;
    }
    *out = (int)d;
    return 1;
}

static INFO_UNUSED int info__array(InfoCtx *c, int obj, const char *key, int required, const char *where)
{
    return info__member(c, obj, key, JM_ARRAY, required, where);
}

/* id and name (and optionally hint) of a scene, tool or action. */
static INFO_UNUSED int info__named(InfoCtx *c, int e, InfoNamed *out, int want_hint, const char *where)
{
    memset(out, 0, sizeof *out);
    out->id = -1;
    if (c->t[e].type != JM_OBJECT) {
        info__bad(c, "%s must be an object, not %s", where, jm_type_name(c->t[e].type));
        return 0;
    }
    int ok = info__int(c, e, "id", &out->id, 1, where);
    if (ok && out->id < 0) {
        info__bad(c, "%s: \"id\" must be 0 or more, not %d", where, out->id);
        ok = 0;
    }
    ok &= info__string(c, e, "name", out->name, sizeof out->name, 1, 1, where);
    if (want_hint) ok &= info__string(c, e, "hint", out->hint, sizeof out->hint, 1, 0, where);
    return ok;
}

static INFO_UNUSED void info__unique_ids(InfoCtx *c, const InfoNamed *items, int n, const char *what)
{
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (items[i].id >= 0 && items[i].id == items[j].id)
                info__bad(c, "%s: id %d is used twice (\"%s\" and \"%s\")", what, items[i].id, items[i].name,
                          items[j].name);
}

static INFO_UNUSED void info__param(InfoCtx *c, int e, int index, InfoParam *p)
{
    char where[96];
    snprintf(where, sizeof where, "params[%d]", index);
    memset(p, 0, sizeof *p);
    p->id = -1;
    if (c->t[e].type != JM_OBJECT) {
        info__bad(c, "%s must be an object, not %s", where, jm_type_name(c->t[e].type));
        return;
    }
    if (info__int(c, e, "id", &p->id, 1, where) && p->id < 0) {
        info__bad(c, "%s: \"id\" must be 0 or more, not %d", where, p->id);
        p->id = -1;
    }
    info__string(c, e, "name", p->name, sizeof p->name, 1, 1, where);
    if (p->name[0]) snprintf(where, sizeof where, "params[%d] (\"%.60s\")", index, p->name);
    info__string(c, e, "unit", p->unit, sizeof p->unit, 0, 0, where);

    int kv = info__member(c, e, "kind", JM_STRING, 1, where);
    p->kind = INFO_RANGE;
    if (kv >= 0) {
        if (jm_eq(c->js, c->t, kv, "range")) p->kind = INFO_RANGE;
        else if (jm_eq(c->js, c->t, kv, "choice")) p->kind = INFO_CHOICE;
        else if (jm_eq(c->js, c->t, kv, "toggle")) p->kind = INFO_TOGGLE;
        else info__bad(c, "%s: \"kind\" must be \"range\", \"choice\" or \"toggle\"", where);
    }

    int restart = 0;
    int rv = info__member(c, e, "restart", JM_TRUE, 0, where);
    if (rv >= 0 && jm_bool(c->t, rv, &restart)) p->restart = restart;

    if (p->kind == INFO_RANGE) {
        int ok = info__number(c, e, "min", &p->min, 1, where);
        ok &= info__number(c, e, "max", &p->max, 1, where);
        ok &= info__number(c, e, "step", &p->step, 1, where);
        ok &= info__number(c, e, "default", &p->def, 1, where);
        if (ok) {
            if (!(p->min < p->max)) info__bad(c, "%s: \"min\" %g must be below \"max\" %g", where, p->min, p->max);
            if (!(p->step > 0.0)) info__bad(c, "%s: \"step\" must be above 0, not %g", where, p->step);
            if (p->def < p->min || p->def > p->max)
                info__bad(c, "%s: \"default\" %g is outside %g..%g", where, p->def, p->min, p->max);
        }
    } else {
        if (p->kind == INFO_CHOICE) {
            int ov = info__array(c, e, "options", 1, where);
            if (ov >= 0) {
                int n = c->t[ov].size;
                if (n < 1) info__bad(c, "%s: \"options\" is empty", where);
                if (n > INFO_MAX_OPTIONS) {
                    info__bad(c, "%s: %d options; this reader keeps at most %d", where, n, INFO_MAX_OPTIONS);
                    n = INFO_MAX_OPTIONS;
                }
                for (int i = 0; i < n; i++) {
                    int o = jm_index(c->t, ov, i);
                    if (c->t[o].type != JM_STRING || jm_string(c->js, c->t, o, p->options[i], sizeof p->options[i]) <= 0)
                        info__bad(c, "%s: options[%d] must be a non-empty string", where, i);
                }
                p->option_count = n;
            }
            p->max = p->option_count > 0 ? p->option_count - 1 : 0;
        } else {
            p->max = 1;
        }
        p->min = 0;
        p->step = 1;
        /* min, max and step are implied; if written, they must agree. */
        double v;
        if (jm_find(c->js, c->t, e, "min") >= 0 && info__number(c, e, "min", &v, 0, where) && v != p->min)
            info__bad(c, "%s: \"min\" must be %g for a %s", where, p->min, p->kind == INFO_CHOICE ? "choice" : "toggle");
        if (jm_find(c->js, c->t, e, "max") >= 0 && info__number(c, e, "max", &v, 0, where) && v != p->max)
            info__bad(c, "%s: \"max\" must be %g for a %s", where, p->max, p->kind == INFO_CHOICE ? "choice" : "toggle");
        if (info__number(c, e, "default", &p->def, 1, where)) {
            if (!info__whole(p->def) || p->def < p->min || p->def > p->max)
                info__bad(c, "%s: \"default\" must be a whole number in %g..%g, not %g", where, p->min, p->max, p->def);
        }
    }

    if (jm_find(c->js, c->t, e, "touch") >= 0 && info__number(c, e, "touch", &p->touch, 0, where)) {
        p->has_touch = 1;
        if (p->touch < p->min || p->touch > p->max)
            info__bad(c, "%s: \"touch\" %g is outside %g..%g", where, p->touch, p->min, p->max);
        if (p->kind != INFO_RANGE && !info__whole(p->touch))
            info__bad(c, "%s: \"touch\" must be a whole number", where);
    }
}

static INFO_UNUSED const InfoParam *info_param_by_id(const DemoInfo *info, int id)
{
    for (int i = 0; i < info->param_count; i++)
        if (info->params[i].id == id) return &info->params[i];
    return NULL;
}

static INFO_UNUSED int info_read(const char *json, DemoInfo *info, InfoReport report, void *ctx)
{
    static JmTok toks[INFO_MAX_TOKENS];
    InfoCtx c;
    c.js = json;
    c.t = toks;
    c.report = report;
    c.ctx = ctx;
    c.problems = 0;
    memset(info, 0, sizeof *info);
    info->tool_param = -1;

    if (!json) {
        info__bad(&c, "demo_info() returned NULL");
        return -1;
    }
    JmError err;
    int n = jm_parse(json, strlen(json), toks, INFO_MAX_TOKENS, &err);
    if (n < 0) {
        info__bad(&c, "demo_info() is not valid JSON: %s at byte %d", err.msg, err.pos);
        return -1;
    }
    if (toks[0].type != JM_OBJECT) {
        info__bad(&c, "demo_info() must be a JSON object, not %s", jm_type_name(toks[0].type));
        return -1;
    }
    const char *top = "info";

    if (info__int(&c, 0, "abi", &info->abi, 1, top) && info->abi != DEMO_ABI)
        info__bad(&c, "info: \"abi\" is %d, but shared/demo.h is version %d", info->abi, DEMO_ABI);

    if (info__string(&c, 0, "id", info->id, sizeof info->id, 1, 1, top)) {
        int ok = (info->id[0] >= 'a' && info->id[0] <= 'z') || (info->id[0] >= '0' && info->id[0] <= '9');
        for (const char *s = info->id; *s; s++)
            if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-')) ok = 0;
        if (!ok) info__bad(&c, "info: \"id\" \"%s\" must use only a-z, 0-9 and '-'", info->id);
    }
    info__string(&c, 0, "name", info->name, sizeof info->name, 1, 1, top);
    info__string(&c, 0, "summary", info->summary, sizeof info->summary, 1, 1, top);
    info__string(&c, 0, "hint", info->hint, sizeof info->hint, 1, 0, top);
    info__string(&c, 0, "about", NULL, 0, 1, 1, top);

    int wv = info__member(&c, 0, "world", JM_OBJECT, 1, top);
    if (wv >= 0) {
        static const char *const keys[4] = { "x0", "y0", "x1", "y1" };
        int ok = 1;
        for (int i = 0; i < 4; i++) ok &= info__number(&c, wv, keys[i], &info->world[i], 1, "info.world");
        if (ok && !(info->world[2] > info->world[0] && info->world[3] > info->world[1]))
            info__bad(&c, "info.world: x1 > x0 and y1 > y0 are required");
    }

    char where[64];
    int sv = info__array(&c, 0, "scenes", 1, top);
    if (sv >= 0) {
        int count = c.t[sv].size;
        if (count < 1) info__bad(&c, "info: \"scenes\" is empty; at least one scene is required");
        if (count > INFO_MAX_SCENES) {
            info__bad(&c, "info: %d scenes; this reader keeps at most %d", count, INFO_MAX_SCENES);
            count = INFO_MAX_SCENES;
        }
        for (int i = 0; i < count; i++) {
            snprintf(where, sizeof where, "scenes[%d]", i);
            info__named(&c, jm_index(c.t, sv, i), &info->scenes[i], 0, where);
        }
        info->scene_count = count;
        info__unique_ids(&c, info->scenes, count, "scenes");
    }

    int pv = info__array(&c, 0, "params", 1, top);
    if (pv >= 0) {
        int count = c.t[pv].size;
        if (count > INFO_MAX_PARAMS) {
            info__bad(&c, "info: %d params; this reader keeps at most %d", count, INFO_MAX_PARAMS);
            count = INFO_MAX_PARAMS;
        }
        for (int i = 0; i < count; i++) info__param(&c, jm_index(c.t, pv, i), i, &info->params[i]);
        info->param_count = count;
        for (int i = 0; i < count; i++)
            for (int j = i + 1; j < count; j++)
                if (info->params[i].id >= 0 && info->params[i].id == info->params[j].id)
                    info__bad(&c, "params: id %d is used twice", info->params[i].id);
    }

    if (info__int(&c, 0, "tool_param", &info->tool_param, 1, top)) {
        if (info->tool_param != -1) {
            const InfoParam *tp = info_param_by_id(info, info->tool_param);
            if (!tp) info__bad(&c, "info: \"tool_param\" %d is not the id of any parameter", info->tool_param);
            else if (tp->kind != INFO_CHOICE)
                info__bad(&c, "info: \"tool_param\" %d must be a choice parameter", info->tool_param);
        }
    } else {
        info->tool_param = -1;
    }

    int tv = info__array(&c, 0, "tools", 1, top);
    if (tv >= 0) {
        int count = c.t[tv].size;
        if (count > INFO_MAX_TOOLS) {
            info__bad(&c, "info: %d tools; this reader keeps at most %d", count, INFO_MAX_TOOLS);
            count = INFO_MAX_TOOLS;
        }
        for (int i = 0; i < count; i++) {
            snprintf(where, sizeof where, "tools[%d]", i);
            info__named(&c, jm_index(c.t, tv, i), &info->tools[i], 1, where);
        }
        info->tool_count = count;
        info__unique_ids(&c, info->tools, count, "tools");
        const InfoParam *tp = info->tool_param >= 0 ? info_param_by_id(info, info->tool_param) : NULL;
        if (info->tool_param == -1 && count > 0)
            info__bad(&c, "info: %d tools are listed but \"tool_param\" is -1", count);
        if (tp && tp->kind == INFO_CHOICE) {
            if (count != tp->option_count)
                info__bad(&c, "info: %d tools but the tool parameter \"%s\" has %d options", count, tp->name,
                          tp->option_count);
            for (int i = 0; i < count; i++)
                if (info->tools[i].id < 0 || info->tools[i].id >= tp->option_count)
                    info__bad(&c, "tools[%d]: id %d is not an option index of \"%s\"", i, info->tools[i].id, tp->name);
        }
    }

    int av = info__array(&c, 0, "actions", 1, top);
    if (av >= 0) {
        int count = c.t[av].size;
        if (count > INFO_MAX_ACTIONS) {
            info__bad(&c, "info: %d actions; this reader keeps at most %d", count, INFO_MAX_ACTIONS);
            count = INFO_MAX_ACTIONS;
        }
        for (int i = 0; i < count; i++) {
            snprintf(where, sizeof where, "actions[%d]", i);
            info__named(&c, jm_index(c.t, av, i), &info->actions[i], 0, where);
        }
        info->action_count = count;
        info__unique_ids(&c, info->actions, count, "actions");
    }

    int mv = info__array(&c, 0, "metrics", 1, top);
    if (mv >= 0) {
        int count = c.t[mv].size;
        if (count > DEMO_MAX_METRICS) {
            info__bad(&c, "info: %d metrics; a frame holds at most %d", count, DEMO_MAX_METRICS);
            count = DEMO_MAX_METRICS;
        }
        for (int i = 0; i < count; i++) {
            int e = jm_index(c.t, mv, i);
            snprintf(where, sizeof where, "metrics[%d]", i);
            if (c.t[e].type != JM_OBJECT) {
                info__bad(&c, "%s must be an object", where);
                continue;
            }
            info__string(&c, e, "name", info->metrics[i].name, sizeof info->metrics[i].name, 1, 1, where);
            info__string(&c, e, "unit", info->metrics[i].unit, sizeof info->metrics[i].unit, 1, 0, where);
        }
        info->metric_count = count;
    }

    return c.problems;
}

#endif /* INFO_READER_H */
