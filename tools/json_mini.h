/* json_mini.h: a small, strict JSON parser (RFC 8259). Header only.
 *
 * It never allocates: the caller passes a fixed pool of tokens, and the
 * parser fills it with one token per value (and one per object key), in
 * document order. Strings stay in the caller's buffer; jm_string() copies and
 * unescapes one on demand.
 *
 * Strict means: one top-level value, no trailing commas, no comments, no
 * leading zeros, no control characters or bad escapes in strings, valid
 * UTF-8, no duplicate keys within an object, and nothing but whitespace after
 * the value. Nesting is limited to JM_MAX_DEPTH.
 *
 *     JmTok toks[256];
 *     JmError err;
 *     int n = jm_parse(text, strlen(text), toks, 256, &err);
 *     if (n < 0) printf("bad JSON at byte %d: %s\n", err.pos, err.msg);
 *     int v = jm_find(text, toks, 0, "name");      // value token, or -1
 *
 * Walking an object:  for (int k = obj + 1, i = 0; i < toks[obj].size; i++,
 *                          k = toks[k + 1].next) { key = k; value = k + 1; }
 * Walking an array:   for (int e = arr + 1, i = 0; i < toks[arr].size; i++,
 *                          e = toks[e].next) { ... }
 * jm_index() and jm_find() do this for you.
 */
#ifndef JSON_MINI_H
#define JSON_MINI_H

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__)
#define JM_UNUSED __attribute__((unused))
#else
#define JM_UNUSED
#endif

#ifndef JM_MAX_DEPTH
#define JM_MAX_DEPTH 64
#endif

typedef enum JmType {
    JM_NONE = 0,
    JM_OBJECT,
    JM_ARRAY,
    JM_STRING,
    JM_NUMBER,
    JM_TRUE,
    JM_FALSE,
    JM_NULL
} JmType;

typedef struct JmTok {
    JmType type;
    int    start; /* first byte; for strings, the byte after the opening quote */
    int    end;   /* one past the last byte; for strings, the closing quote    */
    int    size;  /* objects: key/value pairs; arrays: elements; else 0        */
    int    next;  /* index of the first token after this value's subtree       */
} JmTok;

typedef struct JmError {
    int         pos; /* byte offset where parsing stopped                     */
    const char *msg;
} JmError;

typedef struct JmParser {
    const char *js;
    int         len;
    int         pos;
    JmTok      *toks;
    int         max;
    int         count;
    JmError    *err;
} JmParser;

static JM_UNUSED const char *jm_type_name(JmType t)
{
    switch (t) {
    case JM_OBJECT: return "object";
    case JM_ARRAY:  return "array";
    case JM_STRING: return "string";
    case JM_NUMBER: return "number";
    case JM_TRUE:   return "true";
    case JM_FALSE:  return "false";
    case JM_NULL:   return "null";
    default:        return "nothing";
    }
}

static JM_UNUSED int jm__fail(JmParser *p, const char *msg)
{
    if (p->err) {
        p->err->pos = p->pos;
        p->err->msg = msg;
    }
    return -1;
}

static JM_UNUSED void jm__ws(JmParser *p)
{
    while (p->pos < p->len) {
        char c = p->js[p->pos];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
        p->pos++;
    }
}

static JM_UNUSED int jm__new(JmParser *p, JmType type, int start)
{
    if (p->count >= p->max) return jm__fail(p, "too many tokens for the token pool");
    int i = p->count++;
    p->toks[i].type = type;
    p->toks[i].start = start;
    p->toks[i].end = start;
    p->toks[i].size = 0;
    p->toks[i].next = i + 1;
    return i;
}

static JM_UNUSED int jm__hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Length of one valid UTF-8 sequence at s (at most n bytes), or 0. */
static JM_UNUSED int jm__utf8_len(const unsigned char *s, int n)
{
    unsigned c = s[0];
    if (c < 0x80) return 1;
    int len;
    unsigned min;
    if ((c & 0xE0) == 0xC0) { len = 2; min = 0x80; c &= 0x1F; }
    else if ((c & 0xF0) == 0xE0) { len = 3; min = 0x800; c &= 0x0F; }
    else if ((c & 0xF8) == 0xF0) { len = 4; min = 0x10000; c &= 0x07; }
    else return 0;
    if (len > n) return 0;
    for (int i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80) return 0;
        c = (c << 6) | (s[i] & 0x3F);
    }
    if (c < min || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) return 0;
    return len;
}

static JM_UNUSED int jm__string(JmParser *p)
{
    int i = jm__new(p, JM_STRING, p->pos + 1);
    if (i < 0) return -1;
    p->pos++; /* opening quote */
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->js[p->pos];
        if (c == '"') {
            p->toks[i].end = p->pos;
            p->pos++;
            return i;
        }
        if (c < 0x20) return jm__fail(p, "control character in string");
        if (c == '\\') {
            if (p->pos + 1 >= p->len) return jm__fail(p, "unfinished escape");
            char e = p->js[p->pos + 1];
            if (e == 'u') {
                if (p->pos + 5 >= p->len) return jm__fail(p, "unfinished \\u escape");
                for (int k = 2; k < 6; k++)
                    if (jm__hex(p->js[p->pos + k]) < 0) return jm__fail(p, "bad \\u escape");
                p->pos += 6;
            } else if (strchr("\"\\/bfnrt", e) != NULL && e != '\0') {
                p->pos += 2;
            } else {
                return jm__fail(p, "bad escape in string");
            }
            continue;
        }
        int n = jm__utf8_len((const unsigned char *)p->js + p->pos, p->len - p->pos);
        if (n == 0) return jm__fail(p, "invalid UTF-8 in string");
        p->pos += n;
    }
    return jm__fail(p, "unterminated string");
}

static JM_UNUSED int jm__digits(JmParser *p)
{
    int start = p->pos;
    while (p->pos < p->len && p->js[p->pos] >= '0' && p->js[p->pos] <= '9') p->pos++;
    return p->pos - start;
}

static JM_UNUSED int jm__number(JmParser *p)
{
    int start = p->pos;
    if (p->pos < p->len && p->js[p->pos] == '-') p->pos++;
    if (p->pos >= p->len) return jm__fail(p, "bad number");
    if (p->js[p->pos] == '0') {
        p->pos++;
        if (p->pos < p->len && p->js[p->pos] >= '0' && p->js[p->pos] <= '9')
            return jm__fail(p, "leading zero in number");
    } else if (jm__digits(p) == 0) {
        return jm__fail(p, "bad number");
    }
    if (p->pos < p->len && p->js[p->pos] == '.') {
        p->pos++;
        if (jm__digits(p) == 0) return jm__fail(p, "digits expected after '.'");
    }
    if (p->pos < p->len && (p->js[p->pos] == 'e' || p->js[p->pos] == 'E')) {
        p->pos++;
        if (p->pos < p->len && (p->js[p->pos] == '+' || p->js[p->pos] == '-')) p->pos++;
        if (jm__digits(p) == 0) return jm__fail(p, "digits expected in exponent");
    }
    int i = jm__new(p, JM_NUMBER, start);
    if (i < 0) return -1;
    p->toks[i].end = p->pos;
    return i;
}

static JM_UNUSED int jm__literal(JmParser *p, const char *word, JmType type)
{
    int n = (int)strlen(word);
    if (p->len - p->pos < n || memcmp(p->js + p->pos, word, (size_t)n) != 0)
        return jm__fail(p, "unexpected character");
    int i = jm__new(p, type, p->pos);
    if (i < 0) return -1;
    p->pos += n;
    p->toks[i].end = p->pos;
    return i;
}

static JM_UNUSED int jm__keys_equal(const JmParser *p, int a, int b)
{
    const JmTok *ta = &p->toks[a], *tb = &p->toks[b];
    int la = ta->end - ta->start, lb = tb->end - tb->start;
    return la == lb && memcmp(p->js + ta->start, p->js + tb->start, (size_t)la) == 0;
}

static JM_UNUSED int jm__value(JmParser *p, int depth);

static JM_UNUSED int jm__object(JmParser *p, int depth)
{
    int i = jm__new(p, JM_OBJECT, p->pos);
    if (i < 0) return -1;
    p->pos++; /* { */
    jm__ws(p);
    if (p->pos < p->len && p->js[p->pos] == '}') {
        p->pos++;
    } else {
        for (;;) {
            jm__ws(p);
            if (p->pos >= p->len || p->js[p->pos] != '"') return jm__fail(p, "object key expected");
            int key = jm__string(p);
            if (key < 0) return -1;
            /* Reject a key seen before in this object. */
            for (int k = i + 1, n = 0; n < p->toks[i].size; n++, k = p->toks[k + 1].next)
                if (jm__keys_equal(p, k, key)) return jm__fail(p, "duplicate key in object");
            jm__ws(p);
            if (p->pos >= p->len || p->js[p->pos] != ':') return jm__fail(p, "':' expected");
            p->pos++;
            if (jm__value(p, depth + 1) < 0) return -1;
            p->toks[key].next = key + 1; /* the key token's own subtree */
            p->toks[i].size++;
            jm__ws(p);
            if (p->pos < p->len && p->js[p->pos] == ',') { p->pos++; continue; }
            if (p->pos < p->len && p->js[p->pos] == '}') { p->pos++; break; }
            return jm__fail(p, "',' or '}' expected");
        }
    }
    p->toks[i].end = p->pos;
    p->toks[i].next = p->count;
    return i;
}

static JM_UNUSED int jm__array(JmParser *p, int depth)
{
    int i = jm__new(p, JM_ARRAY, p->pos);
    if (i < 0) return -1;
    p->pos++; /* [ */
    jm__ws(p);
    if (p->pos < p->len && p->js[p->pos] == ']') {
        p->pos++;
    } else {
        for (;;) {
            if (jm__value(p, depth + 1) < 0) return -1;
            p->toks[i].size++;
            jm__ws(p);
            if (p->pos < p->len && p->js[p->pos] == ',') { p->pos++; continue; }
            if (p->pos < p->len && p->js[p->pos] == ']') { p->pos++; break; }
            return jm__fail(p, "',' or ']' expected");
        }
    }
    p->toks[i].end = p->pos;
    p->toks[i].next = p->count;
    return i;
}

static JM_UNUSED int jm__value(JmParser *p, int depth)
{
    if (depth > JM_MAX_DEPTH) return jm__fail(p, "nested too deeply");
    jm__ws(p);
    if (p->pos >= p->len) return jm__fail(p, "value expected");
    char c = p->js[p->pos];
    switch (c) {
    case '{': return jm__object(p, depth);
    case '[': return jm__array(p, depth);
    case '"': return jm__string(p);
    case 't': return jm__literal(p, "true", JM_TRUE);
    case 'f': return jm__literal(p, "false", JM_FALSE);
    case 'n': return jm__literal(p, "null", JM_NULL);
    default:
        if (c == '-' || (c >= '0' && c <= '9')) return jm__number(p);
        return jm__fail(p, "unexpected character");
    }
}

/* Parse len bytes of js. Returns the number of tokens used (token 0 is the
 * top-level value), or -1 with err filled in. */
static JM_UNUSED int jm_parse(const char *js, size_t len, JmTok *toks, int max_toks, JmError *err)
{
    JmParser p;
    p.js = js;
    p.len = len > 0x7FFFFFFF ? 0x7FFFFFFF : (int)len;
    p.pos = 0;
    p.toks = toks;
    p.max = max_toks;
    p.count = 0;
    p.err = err;
    if (err) {
        err->pos = 0;
        err->msg = "";
    }
    if (!js || !toks || max_toks <= 0) return jm__fail(&p, "nothing to parse");
    if (jm__value(&p, 0) < 0) return -1;
    jm__ws(&p);
    if (p.pos != p.len) return jm__fail(&p, "unexpected text after the JSON value");
    return p.count;
}

/* Value token of `key` in object token `obj`, or -1. Keys are compared as
 * raw bytes, so a key written with escapes only matches the same escapes. */
static JM_UNUSED int jm_find(const char *js, const JmTok *t, int obj, const char *key)
{
    if (obj < 0 || t[obj].type != JM_OBJECT) return -1;
    size_t n = strlen(key);
    for (int k = obj + 1, i = 0; i < t[obj].size; i++, k = t[k + 1].next) {
        if ((size_t)(t[k].end - t[k].start) == n && memcmp(js + t[k].start, key, n) == 0) return k + 1;
    }
    return -1;
}

/* Token of element `index` of array token `arr`, or -1. */
static JM_UNUSED int jm_index(const JmTok *t, int arr, int index)
{
    if (arr < 0 || t[arr].type != JM_ARRAY || index < 0 || index >= t[arr].size) return -1;
    int e = arr + 1;
    for (int i = 0; i < index; i++) e = t[e].next;
    return e;
}

/* 1 if string token i equals s byte for byte (no unescaping). */
static JM_UNUSED int jm_eq(const char *js, const JmTok *t, int i, const char *s)
{
    if (i < 0 || t[i].type != JM_STRING) return 0;
    size_t n = strlen(s);
    return (size_t)(t[i].end - t[i].start) == n && memcmp(js + t[i].start, s, n) == 0;
}

/* Number token i as a double. Returns 1 on success. */
static JM_UNUSED int jm_number(const char *js, const JmTok *t, int i, double *out)
{
    if (i < 0 || t[i].type != JM_NUMBER) return 0;
    char buf[128];
    int n = t[i].end - t[i].start;
    if (n <= 0 || n >= (int)sizeof buf) return 0;
    memcpy(buf, js + t[i].start, (size_t)n);
    buf[n] = '\0';
    char *endp = NULL;
    double v = strtod(buf, &endp);
    if (endp != buf + n) return 0;
    *out = v;
    return 1;
}

/* Boolean token i. Returns 1 on success. */
static JM_UNUSED int jm_bool(const JmTok *t, int i, int *out)
{
    if (i < 0) return 0;
    if (t[i].type == JM_TRUE) { *out = 1; return 1; }
    if (t[i].type == JM_FALSE) { *out = 0; return 1; }
    return 0;
}

static JM_UNUSED int jm__put(char *buf, size_t n, size_t *w, unsigned char c)
{
    if (*w + 1 >= n) return 0;
    buf[(*w)++] = (char)c;
    return 1;
}

/* Copy string token i into buf (size n), unescaped and NUL-terminated.
 * Returns the full unescaped length (which may exceed n - 1: the copy is then
 * truncated at a character boundary), or -1 if i is not a string. */
static JM_UNUSED int jm_string(const char *js, const JmTok *t, int i, char *buf, size_t n)
{
    if (i < 0 || t[i].type != JM_STRING) {
        if (buf && n) buf[0] = '\0';
        return -1;
    }
    size_t w = 0;
    int total = 0, full = 1;
    for (int k = t[i].start; k < t[i].end;) {
        unsigned char tmp[4];
        int tn = 0;
        unsigned char c = (unsigned char)js[k];
        if (c != '\\') {
            int len = jm__utf8_len((const unsigned char *)js + k, t[i].end - k);
            if (len <= 0) len = 1;
            for (int b = 0; b < len; b++) tmp[tn++] = (unsigned char)js[k + b];
            k += len;
        } else {
            char e = js[k + 1];
            k += 2;
            switch (e) {
            case 'b': tmp[tn++] = '\b'; break;
            case 'f': tmp[tn++] = '\f'; break;
            case 'n': tmp[tn++] = '\n'; break;
            case 'r': tmp[tn++] = '\r'; break;
            case 't': tmp[tn++] = '\t'; break;
            case 'u': {
                unsigned cp = 0;
                for (int h = 0; h < 4; h++) cp = cp * 16u + (unsigned)jm__hex(js[k + h]);
                k += 4;
                /* A surrogate pair makes one code point. */
                if (cp >= 0xD800 && cp <= 0xDBFF && k + 5 < t[i].end && js[k] == '\\' && js[k + 1] == 'u') {
                    unsigned lo = 0;
                    int ok = 1;
                    for (int h = 0; h < 4; h++) {
                        int d = jm__hex(js[k + 2 + h]);
                        if (d < 0) ok = 0;
                        lo = lo * 16u + (unsigned)(d < 0 ? 0 : d);
                    }
                    if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                        k += 6;
                    }
                }
                if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD; /* lone surrogate */
                if (cp < 0x80) {
                    tmp[tn++] = (unsigned char)cp;
                } else if (cp < 0x800) {
                    tmp[tn++] = (unsigned char)(0xC0 | (cp >> 6));
                    tmp[tn++] = (unsigned char)(0x80 | (cp & 0x3F));
                } else if (cp < 0x10000) {
                    tmp[tn++] = (unsigned char)(0xE0 | (cp >> 12));
                    tmp[tn++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
                    tmp[tn++] = (unsigned char)(0x80 | (cp & 0x3F));
                } else {
                    tmp[tn++] = (unsigned char)(0xF0 | (cp >> 18));
                    tmp[tn++] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
                    tmp[tn++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
                    tmp[tn++] = (unsigned char)(0x80 | (cp & 0x3F));
                }
                break;
            }
            default: tmp[tn++] = (unsigned char)e; break; /* \" \\ \/ */
            }
        }
        total += tn;
        if (full && buf && n) {
            if (w + (size_t)tn + 1 > n) {
                full = 0; /* keep whole characters only */
            } else {
                for (int b = 0; b < tn; b++) jm__put(buf, n, &w, tmp[b]);
            }
        }
    }
    if (buf && n) buf[w] = '\0';
    return total;
}

#endif /* JSON_MINI_H */
