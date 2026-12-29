/* optics.h: exact 2D ray tracing through glass (SPEC 10.4).
 *
 * The glass is a set of convex or concave pieces, each a closed boundary of
 * straight edges and circular arcs. A light ray is traced exactly: every
 * intersection is solved in closed form, and at every surface the ray splits
 * into a reflected and a refracted ray whose powers follow the Fresnel
 * equations. There is no time step anywhere in this file.
 *
 * Units: lengths in centimetres, angles in radians, wavelengths in nanometres
 * (the Cauchy law takes micrometres, converted inside opt_index).
 *
 * Polarisation: in 2D every plane of incidence is the drawing plane, so the
 * s part (electric field out of the plane) and the p part (field in the plane)
 * never mix. Each ray therefore carries both powers, is and ip, and each is
 * split with its own Fresnel coefficients. Unpolarised light is is = ip = 0.5.
 * This is exact, and costs no extra rays.
 *
 * Media: a hit whose surface normal faces the ray is glass entering (air ->
 * glass); otherwise it is glass leaving (glass -> air). Rays therefore need no
 * record of the medium they are in, and a light that starts inside glass is
 * handled by its first hit. The price is that pieces must not overlap: where
 * they do, every surface is still treated as glass against air.
 *
 * No allocation and no recursion: the splitting tree is walked with a fixed
 * stack of OPT_MAX_DEPTH + 2 entries, and the output is a caller's array. */
#ifndef OPTICS_H
#define OPTICS_H

#include <stdint.h>

#define OPT_PI 3.14159265358979323846

#define OPT_MAX_BODIES   8      /* glass pieces in one scene                */
#define OPT_MAX_EDGES    8      /* boundary pieces of one glass piece       */
#define OPT_MAX_DEPTH    32     /* surfaces one path of light may meet      */
#define OPT_MAX_SEGMENTS 65536  /* the demo's cap on segments in one trace  */

/* Cauchy dispersion n(lambda) = A + B / lambda^2, lambda in micrometres.
 * Close to Schott BK7 (SPEC 10.4). */
#define OPT_CAUCHY_A 1.5046
#define OPT_CAUCHY_B 0.0042

enum { OPT_EDGE_LINE = 0, OPT_EDGE_ARC = 1 };

/* One piece of a boundary. Boundaries run anticlockwise, so the glass is on
 * the left of the direction of travel and the outward normal on the right. */
typedef struct OptEdge {
    int    kind;           /* OPT_EDGE_LINE or OPT_EDGE_ARC                    */
    double x0, y0, x1, y1; /* start and end points, in boundary order          */
    double cx, cy, r;      /* arc: centre and radius                           */
    double a0, sweep;      /* arc: start angle and signed sweep. sweep > 0 runs
                              anticlockwise round the centre, so the arc bulges
                              outwards (convex); sweep < 0 is a concave face.  */
} OptEdge;

typedef struct OptBody {
    int     edge_count;
    OptEdge local[OPT_MAX_EDGES]; /* shape, about the body's own origin       */
    OptEdge world[OPT_MAX_EDGES]; /* the same after opt_body_place            */
    double  x, y, angle;          /* placement: origin and rotation           */
    double  bound_r;              /* every boundary point is within bound_r of
                                     (x, y): a cheap test that a ray misses   */
    double  cauchy_a, cauchy_b;   /* this piece's dispersion law              */
} OptBody;

typedef struct OptScene {
    int     body_count;
    OptBody body[OPT_MAX_BODIES];
    double  box_x0, box_y0, box_x1, box_y1; /* rays that hit no glass end here */
} OptScene;

/* A ray to trace. The direction need not be normalised. */
typedef struct OptRay {
    double x, y;
    double dx, dy;
    double is, ip;     /* power in s and p polarisation                       */
    double lambda_nm;
} OptRay;

/* One straight piece of a light path. */
typedef struct OptSegment {
    double  x0, y0, x1, y1;
    double  is, ip;    /* power carried along this segment                    */
    float   lambda_nm;
    int32_t parent;    /* segment this one split from; -1 for a source ray    */
    int16_t depth;     /* surfaces the light met before this segment          */
    int8_t  end_body;  /* surface the segment ends on, or -1 if it reached    */
    int8_t  end_edge;  /*   the scene box                                     */
} OptSegment;

typedef struct OptConfig {
    double min_strength; /* drop a branch at or below this fraction of the
                            power its source ray started with (0.005 = 0.5%) */
    int    max_depth;    /* a path stops after meeting this many surfaces     */
    int    cap;          /* size of the output array                          */
} OptConfig;

typedef struct OptStats {
    int count;     /* segments written                                        */
    int truncated; /* 1 if the cap cut a tree short                           */
    int tir;       /* total internal reflections                              */
} OptStats;

typedef struct OptHit {
    double t;      /* distance along the (normalised) ray                     */
    int    body, edge;
    double nx, ny; /* outward unit normal of the glass at the hit             */
} OptHit;

/* Power fractions at one surface. R + T = 1 follows from the formulas; it is
 * not imposed, which is what the energy check in test.c relies on. */
typedef struct OptFresnel {
    double rs, rp; /* reflected power, s and p                                */
    double ts, tp; /* transmitted power, s and p                              */
    double cos_t;  /* cosine of the refraction angle (0 under TIR)            */
    int    tir;    /* 1: total internal reflection, no refracted ray          */
} OptFresnel;

/* ---- Shapes (all in local coordinates, then placed at the origin) -------
 * Each builder resets the body, gives it the default BK7-like dispersion,
 * and returns 1, or 0 if the shape is impossible. Call opt_body_place after. */

/* Polygon from n (3 .. OPT_MAX_EDGES) corners as x, y pairs, in either
 * winding; the builder makes it anticlockwise. Must be simple (no crossing). */
int opt_body_polygon(OptBody *b, const double *xy, int n);

/* Full circle of radius r about the origin. */
int opt_body_circle(OptBody *b, double r);

/* Half disc: flat face on y = 0 from x = -r to r, arc below it. The origin is
 * the centre of the flat face, so rotating about it keeps that point fixed. */
int opt_body_semicircle(OptBody *b, double r);

/* Converging lens on the x axis, vertices at x = -d/2 and x = +d/2.
 * ra: radius of the left face, rb: radius of the right face, both convex;
 * 0 means flat. Both flat, or a thickness too great for the radii to meet
 * at a rim, returns 0. */
int opt_body_lens(OptBody *b, double ra, double rb, double d);

/* Move and turn a body: world = rotate(local, angle) + (x, y). */
void opt_body_place(OptBody *b, double x, double y, double angle);

/* Refractive index of a body's glass at a wavelength in nanometres. */
double opt_index(const OptBody *b, double lambda_nm);

/* 1 if the point is inside the body. */
int opt_body_contains(const OptBody *b, double x, double y);

/* Boundary as a closed polygon for drawing: corners of every edge, plus
 * points along arcs no more than max_angle apart. Returns the number of
 * points written as x, y pairs (the first point is not repeated). */
int opt_body_outline(const OptBody *b, double max_angle, double *xy, int max_points);

/* ---- Tracing -------------------------------------------------------------- */

/* Nearest surface along a ray with unit direction (dx, dy). skip_body and
 * skip_edge name the surface the ray starts on (-1 for none): a straight edge
 * cannot be met again, and an arc is solved for its far root only. */
int opt_nearest_hit(const OptScene *s, double ox, double oy, double dx, double dy, int skip_body,
                    int skip_edge, OptHit *hit);

/* Fresnel power coefficients from medium n1 into medium n2 at incidence
 * cos_i (0 .. 1). */
void opt_fresnel(double n1, double n2, double cos_i, OptFresnel *f);

/* Trace every ray and its whole splitting tree. Writes segments to out
 * (cfg->cap of them at most) and returns the count. Each source ray gets an
 * equal share of the space still free, so a cap that bites thins every part
 * of a beam a little instead of dropping its last rays. stats may be NULL. */
int opt_trace(const OptScene *s, const OptRay *rays, int nrays, const OptConfig *cfg,
              OptSegment *out, OptStats *stats);

#endif /* OPTICS_H */
