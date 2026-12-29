/* results.h: how physics tests record what they measured (SPEC 12.2).
 *
 * Each demos/<name>/test.c calls results_begin, then results_check once per
 * check, then returns results_end(). That prints every check and writes
 * results/<name>-<build>.json, which the page reads, so no accuracy number is
 * ever typed by hand.
 *
 * The output folder is $RESULTS_DIR, or "results" if it is not set. The build
 * passes -DDEMO_BUILD_KIND="native" or "wasm", -DDEMO_COMMIT="<sha>", and for
 * variant builds -DDEMO_VARIANT="medium", which makes the file
 * results/<demo>-<variant>-<build>.json.
 * Only tests include this file; demo builds never do. */
#ifndef DEMO_RESULTS_H
#define DEMO_RESULTS_H

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DEMO_BUILD_KIND
#define DEMO_BUILD_KIND "native"
#endif
#ifndef DEMO_COMMIT
#define DEMO_COMMIT "unknown"
#endif

#if defined(__GNUC__)
#define RESULTS_UNUSED __attribute__((unused))
#else
#define RESULTS_UNUSED
#endif

#define RESULTS_MAX 64

typedef struct ResultCheck {
    char   name[96];
    char   unit[16];
    double measured, reference, error, tolerance;
    int    pass, headline;
} ResultCheck;

static struct {
    char        demo[32];
    int         count;
    int         failed;
    ResultCheck checks[RESULTS_MAX];
} results_state;

static RESULTS_UNUSED void results_begin(const char *demo)
{
    memset(&results_state, 0, sizeof results_state);
#ifdef DEMO_VARIANT
    /* Variant builds (the water quality levels) write results/<demo>-<variant>-<build>.json. */
    snprintf(results_state.demo, sizeof results_state.demo, "%s-%s", demo, DEMO_VARIANT);
#else
    snprintf(results_state.demo, sizeof results_state.demo, "%s", demo);
#endif
}

/* Record one check. `error` is whatever the check compares with `tolerance`
 * (a relative error, an absolute difference ...); say which in `name` or
 * `unit`. pass must be computed by the caller from error and tolerance.
 * headline = 1 marks the one result the page shows for this demo. */
static RESULTS_UNUSED int results_check(const char *name, double measured, double reference, double error,
                         double tolerance, const char *unit, int pass, int headline)
{
    if (!isfinite(measured) || !isfinite(error)) pass = 0;
    printf("%-4s %-60s measured %.6g  reference %.6g  error %.4g  tolerance %.4g %s\n",
           pass ? "ok" : "FAIL", name, measured, reference, error, tolerance, unit ? unit : "");
    fflush(stdout);
    if (!pass) results_state.failed++;
    if (results_state.count >= RESULTS_MAX) return pass;
    ResultCheck *c = &results_state.checks[results_state.count++];
    snprintf(c->name, sizeof c->name, "%s", name);
    snprintf(c->unit, sizeof c->unit, "%s", unit ? unit : "");
    c->measured = measured;
    c->reference = reference;
    c->error = error;
    c->tolerance = tolerance;
    c->pass = pass;
    c->headline = headline;
    return pass;
}

static RESULTS_UNUSED void results_json_string(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', f);
        if ((unsigned char)*s >= 0x20) fputc(*s, f);
    }
    fputc('"', f);
}

static RESULTS_UNUSED void results_json_number(FILE *f, double v)
{
    if (isfinite(v)) fprintf(f, "%.17g", v); /* exact: hash halves need 10 digits */
    else fputs("null", f);
}

/* Writes the file and returns the process exit code: 0 if all passed. */
static RESULTS_UNUSED int results_end(void)
{
    const char *dir = getenv("RESULTS_DIR");
    if (!dir || !*dir) dir = "results";
    char path[512];
    snprintf(path, sizeof path, "%s/%s-%s.json", dir, results_state.demo, DEMO_BUILD_KIND);
    FILE *f = fopen(path, "w");
    if (f) {
        fputs("{\n  \"demo\": ", f);
        results_json_string(f, results_state.demo);
        fputs(",\n  \"build\": ", f);
        results_json_string(f, DEMO_BUILD_KIND);
        fputs(",\n  \"commit\": ", f);
        results_json_string(f, DEMO_COMMIT);
        fputs(",\n  \"checks\": [\n", f);
        for (int i = 0; i < results_state.count; i++) {
            ResultCheck *c = &results_state.checks[i];
            fputs("    {\"name\": ", f);
            results_json_string(f, c->name);
            fputs(", \"measured\": ", f);
            results_json_number(f, c->measured);
            fputs(", \"reference\": ", f);
            results_json_number(f, c->reference);
            fputs(", \"error\": ", f);
            results_json_number(f, c->error);
            fputs(", \"tolerance\": ", f);
            results_json_number(f, c->tolerance);
            fputs(", \"unit\": ", f);
            results_json_string(f, c->unit);
            fprintf(f, ", \"pass\": %s, \"headline\": %s}%s\n", c->pass ? "true" : "false",
                    c->headline ? "true" : "false", i + 1 < results_state.count ? "," : "");
        }
        fputs("  ]\n}\n", f);
        fclose(f);
    } else {
        fprintf(stderr, "results: cannot write %s\n", path);
    }
    printf("%s: %d of %d checks passed\n", results_state.demo,
           results_state.count - results_state.failed, results_state.count);
    return results_state.failed ? 1 : 0;
}

#endif /* DEMO_RESULTS_H */
