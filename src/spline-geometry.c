#include "spline-geometry.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static double
clamp01 (double v)
{
  if (v < 0.0) return 0.0;
  if (v > 1.0) return 1.0;
  return v;
}

SplineRect
spline_rect_normalize (SplineRect r)
{
  if (r.w < 0.0) {
    r.x += r.w;
    r.w = -r.w;
  }
  if (r.h < 0.0) {
    r.y += r.h;
    r.h = -r.h;
  }
  return r;
}

SplineRect
spline_rect_union (SplineRect a, SplineRect b)
{
  double x1 = MIN (a.x, b.x);
  double y1 = MIN (a.y, b.y);
  double x2 = MAX (a.x + a.w, b.x + b.w);
  double y2 = MAX (a.y + a.h, b.y + b.h);
  return (SplineRect) { x1, y1, x2 - x1, y2 - y1 };
}

gboolean
spline_rect_intersects (SplineRect a, SplineRect b)
{
  return a.x <= b.x + b.w &&
         a.x + a.w >= b.x &&
         a.y <= b.y + b.h &&
         a.y + a.h >= b.y;
}

gboolean
spline_rect_contains (SplineRect r, double x, double y, double margin)
{
  return x >= r.x - margin && x <= r.x + r.w + margin &&
         y >= r.y - margin && y <= r.y + r.h + margin;
}

SplineRect
spline_rect_expanded (SplineRect r, double pad)
{
  return (SplineRect) { r.x - pad, r.y - pad, r.w + 2.0 * pad, r.h + 2.0 * pad };
}

/* ============================================================================
 * Transform2D
 * ============================================================================ */

SplineTransform
spline_transform_identity (void)
{
  return (SplineTransform) { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
}

SplineTransform
spline_transform_translate (double tx, double ty)
{
  return (SplineTransform) { 1.0, 0.0, 0.0, 1.0, tx, ty };
}

SplineTransform
spline_transform_scale (double sx, double sy, double cx, double cy)
{
  SplineTransform s = { sx, 0.0, 0.0, sy, 0.0, 0.0 };
  if (cx == 0.0 && cy == 0.0)
    return s;
  return spline_transform_multiply (
      spline_transform_translate (cx, cy),
      spline_transform_multiply (s, spline_transform_translate (-cx, -cy)));
}

SplineTransform
spline_transform_rotate (double deg, double cx, double cy)
{
  double rad = deg * (M_PI / 180.0);
  double c = cos (rad);
  double s = sin (rad);
  SplineTransform rot = { c, s, -s, c, 0.0, 0.0 };
  if (cx == 0.0 && cy == 0.0)
    return rot;
  return spline_transform_multiply (
      spline_transform_translate (cx, cy),
      spline_transform_multiply (rot, spline_transform_translate (-cx, -cy)));
}

SplineTransform
spline_transform_skew_x (double deg)
{
  return (SplineTransform) { 1.0, 0.0, tan (deg * (M_PI / 180.0)), 1.0, 0.0, 0.0 };
}

SplineTransform
spline_transform_skew_y (double deg)
{
  return (SplineTransform) { 1.0, tan (deg * (M_PI / 180.0)), 0.0, 1.0, 0.0, 0.0 };
}

SplineTransform
spline_transform_multiply (SplineTransform a, SplineTransform b)
{
  return (SplineTransform) {
    .a = a.a * b.a + a.c * b.b,
    .b = a.b * b.a + a.d * b.b,
    .c = a.a * b.c + a.c * b.d,
    .d = a.b * b.c + a.d * b.d,
    .e = a.a * b.e + a.c * b.f + a.e,
    .f = a.b * b.e + a.d * b.f + a.f,
  };
}

SplineTransform
spline_transform_invert (SplineTransform tf)
{
  double det = tf.a * tf.d - tf.b * tf.c;
  if (fabs (det) < 1e-12)
    return spline_transform_identity ();
  double inv = 1.0 / det;
  return (SplineTransform) {
    .a = tf.d * inv,
    .b = -tf.b * inv,
    .c = -tf.c * inv,
    .d = tf.a * inv,
    .e = (tf.c * tf.f - tf.d * tf.e) * inv,
    .f = (tf.b * tf.e - tf.a * tf.f) * inv,
  };
}

void
spline_transform_apply (SplineTransform tf, double x, double y, double *ox, double *oy)
{
  double rx = tf.a * x + tf.c * y + tf.e;
  double ry = tf.b * x + tf.d * y + tf.f;
  if (ox) *ox = rx;
  if (oy) *oy = ry;
}

SplineRect
spline_transform_apply_rect (SplineTransform tf, SplineRect r)
{
  double xs[4], ys[4];
  spline_transform_apply (tf, r.x, r.y, &xs[0], &ys[0]);
  spline_transform_apply (tf, r.x + r.w, r.y, &xs[1], &ys[1]);
  spline_transform_apply (tf, r.x + r.w, r.y + r.h, &xs[2], &ys[2]);
  spline_transform_apply (tf, r.x, r.y + r.h, &xs[3], &ys[3]);
  double minx = xs[0], maxx = xs[0], miny = ys[0], maxy = ys[0];
  for (int i = 1; i < 4; i++) {
    minx = MIN (minx, xs[i]);
    maxx = MAX (maxx, xs[i]);
    miny = MIN (miny, ys[i]);
    maxy = MAX (maxy, ys[i]);
  }
  return (SplineRect) { minx, miny, maxx - minx, maxy - miny };
}

gboolean
spline_transform_is_identity (SplineTransform tf)
{
  return fabs (tf.a - 1.0) < 1e-9 && fabs (tf.b) < 1e-9 &&
         fabs (tf.c) < 1e-9 && fabs (tf.d - 1.0) < 1e-9 &&
         fabs (tf.e) < 1e-9 && fabs (tf.f) < 1e-9;
}

SplineTransform
spline_transform_from_svg (const char *str)
{
  SplineTransform res = spline_transform_identity ();
  if (!str || !*str)
    return res;

  const char *p = str;
  while (*p) {
    while (*p && (g_ascii_isspace (*p) || *p == ','))
      p++;
    if (!*p)
      break;
    const char *name_start = p;
    while (*p && g_ascii_isalpha (*p))
      p++;
    gsize name_len = (gsize) (p - name_start);
    while (*p && *p != '(')
      p++;
    if (*p != '(')
      break;
    p++;
    double nums[8] = { 0 };
    int n_nums = 0;
    while (*p && *p != ')') {
      while (*p && (g_ascii_isspace (*p) || *p == ','))
        p++;
      if (*p == ')')
        break;
      char *end = NULL;
      double val = g_ascii_strtod (p, &end);
      if (end == p)
        break;
      if (n_nums < 8)
        nums[n_nums++] = val;
      p = end;
    }
    if (*p == ')')
      p++;

    SplineTransform tf = spline_transform_identity ();
    if (name_len == 9 && g_ascii_strncasecmp (name_start, "translate", 9) == 0 && n_nums >= 1) {
      tf = spline_transform_translate (nums[0], n_nums >= 2 ? nums[1] : 0.0);
    } else if (name_len == 5 && g_ascii_strncasecmp (name_start, "scale", 5) == 0 && n_nums >= 1) {
      tf = spline_transform_scale (nums[0], n_nums >= 2 ? nums[1] : nums[0], 0.0, 0.0);
    } else if (name_len == 6 && g_ascii_strncasecmp (name_start, "rotate", 6) == 0 && n_nums >= 1) {
      tf = spline_transform_rotate (nums[0],
                                    n_nums >= 3 ? nums[1] : 0.0,
                                    n_nums >= 3 ? nums[2] : 0.0);
    } else if (name_len == 5 && g_ascii_strncasecmp (name_start, "skewX", 5) == 0 && n_nums >= 1) {
      tf = spline_transform_skew_x (nums[0]);
    } else if (name_len == 5 && g_ascii_strncasecmp (name_start, "skewY", 5) == 0 && n_nums >= 1) {
      tf = spline_transform_skew_y (nums[0]);
    } else if (name_len == 6 && g_ascii_strncasecmp (name_start, "matrix", 6) == 0 && n_nums >= 6) {
      tf = (SplineTransform) { nums[0], nums[1], nums[2], nums[3], nums[4], nums[5] };
    }
    res = spline_transform_multiply (res, tf);
  }
  return res;
}

char *
spline_transform_to_svg (SplineTransform tf)
{
  if (spline_transform_is_identity (tf))
    return g_strdup ("");
  char b[6][G_ASCII_DTOSTR_BUF_SIZE];
  g_ascii_formatd (b[0], sizeof (b[0]), "%.6g", tf.a);
  g_ascii_formatd (b[1], sizeof (b[1]), "%.6g", tf.b);
  g_ascii_formatd (b[2], sizeof (b[2]), "%.6g", tf.c);
  g_ascii_formatd (b[3], sizeof (b[3]), "%.6g", tf.d);
  g_ascii_formatd (b[4], sizeof (b[4]), "%.6g", tf.e);
  g_ascii_formatd (b[5], sizeof (b[5]), "%.6g", tf.f);
  return g_strdup_printf ("matrix(%s,%s,%s,%s,%s,%s)", b[0], b[1], b[2], b[3], b[4], b[5]);
}

/* ============================================================================
 * Color Parsing & Formatting
 * ============================================================================ */

static int
hex_val (char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return 0;
}

SplineColor
spline_color_from_hex (const char *hex)
{
  SplineColor c = { 0.0, 0.0, 0.0, 1.0 };
  if (!hex)
    return c;
  if (*hex == '#')
    hex++;
  gsize len = strlen (hex);
  if (len == 3 || len == 4) {
    c.r = (hex_val (hex[0]) * 17) / 255.0;
    c.g = (hex_val (hex[1]) * 17) / 255.0;
    c.b = (hex_val (hex[2]) * 17) / 255.0;
    if (len == 4)
      c.a = (hex_val (hex[3]) * 17) / 255.0;
  } else if (len == 6 || len == 8) {
    c.r = (hex_val (hex[0]) * 16 + hex_val (hex[1])) / 255.0;
    c.g = (hex_val (hex[2]) * 16 + hex_val (hex[3])) / 255.0;
    c.b = (hex_val (hex[4]) * 16 + hex_val (hex[5])) / 255.0;
    if (len == 8)
      c.a = (hex_val (hex[6]) * 16 + hex_val (hex[7])) / 255.0;
  }
  return c;
}

typedef struct {
  const char *name;
  const char *hex;
} NamedColor;

static const NamedColor NAMED_COLORS[] = {
  { "black", "#000000" },   { "white", "#ffffff" },   { "red", "#ff0000" },
  { "green", "#008000" },   { "lime", "#00ff00" },    { "blue", "#0000ff" },
  { "yellow", "#ffff00" },  { "cyan", "#00ffff" },    { "aqua", "#00ffff" },
  { "magenta", "#ff00ff" }, { "fuchsia", "#ff00ff" }, { "silver", "#c0c0c0" },
  { "gray", "#808080" },    { "grey", "#808080" },    { "maroon", "#800000" },
  { "olive", "#808000" },   { "purple", "#800080" },  { "teal", "#008080" },
  { "navy", "#000080" },    { "orange", "#ffa500" },  { "pink", "#ffc0cb" },
  { "brown", "#a52a2a" },   { "gold", "#ffd700" },    { "indigo", "#4b0082" },
  { "violet", "#ee82ee" },  { "coral", "#ff7f50" },   { "crimson", "#dc143c" },
  { "tomato", "#ff6347" },  { "salmon", "#fa8072" },  { "skyblue", "#87ceeb" },
  { "royalblue", "#4169e1" }, { "steelblue", "#4682b4" }, { "rebeccapurple", "#663399" },
};

gboolean
spline_color_from_svg (const char *str, SplineColor *out)
{
  if (!str || !*str)
    return FALSE;
  g_autofree char *s = g_strstrip (g_ascii_strdown (str, -1));
  if (g_strcmp0 (s, "none") == 0)
    return FALSE;
  if (g_strcmp0 (s, "transparent") == 0) {
    if (out) *out = (SplineColor) { 0.0, 0.0, 0.0, 0.0 };
    return TRUE;
  }
  if (s[0] == '#') {
    if (out) *out = spline_color_from_hex (s);
    return TRUE;
  }
  for (guint i = 0; i < G_N_ELEMENTS (NAMED_COLORS); i++) {
    if (g_strcmp0 (s, NAMED_COLORS[i].name) == 0) {
      if (out) *out = spline_color_from_hex (NAMED_COLORS[i].hex);
      return TRUE;
    }
  }
  if (g_str_has_prefix (s, "rgb(") || g_str_has_prefix (s, "rgba(")) {
    const char *p = strchr (s, '(');
    if (!p) return FALSE;
    p++;
    double ch[4] = { 0, 0, 0, 1.0 };
    for (int i = 0; i < 4 && *p && *p != ')'; i++) {
      while (*p && (g_ascii_isspace (*p) || *p == ','))
        p++;
      char *end = NULL;
      double val = g_ascii_strtod (p, &end);
      if (end == p) break;
      p = end;
      if (*p == '%') {
        val /= 100.0;
        p++;
      } else if (i < 3) {
        val /= 255.0;
      }
      ch[i] = clamp01 (val);
    }
    if (out) *out = (SplineColor) { ch[0], ch[1], ch[2], ch[3] };
    return TRUE;
  }
  return FALSE;
}

void
spline_color_to_hex (SplineColor c, gboolean include_alpha, char *buf, gsize buf_len)
{
  int ri = (int) lround (clamp01 (c.r) * 255.0);
  int gi = (int) lround (clamp01 (c.g) * 255.0);
  int bi = (int) lround (clamp01 (c.b) * 255.0);
  if (include_alpha && c.a < 0.999) {
    int ai = (int) lround (clamp01 (c.a) * 255.0);
    g_snprintf (buf, buf_len, "#%02x%02x%02x%02x", ri, gi, bi, ai);
  } else {
    g_snprintf (buf, buf_len, "#%02x%02x%02x", ri, gi, bi);
  }
}

/* ============================================================================
 * Cubic Bezier, Arcs, RDP & Catmull-Rom Fitting
 * ============================================================================ */

SplinePoint
spline_eval_cubic (SplinePoint p0, SplinePoint p1, SplinePoint p2, SplinePoint p3, double t)
{
  double u = 1.0 - t;
  double uu = u * u;
  double tt = t * t;
  return (SplinePoint) {
    .x = uu * u * p0.x + 3.0 * uu * t * p1.x + 3.0 * u * tt * p2.x + tt * t * p3.x,
    .y = uu * u * p0.y + 3.0 * uu * t * p1.y + 3.0 * u * tt * p2.y + tt * t * p3.y,
  };
}

static int
cubic_extrema_1d (double a, double b, double c, double d, double out_t[2])
{
  double qa = -a + 3.0 * b - 3.0 * c + d;
  double qb = 2.0 * (a - 2.0 * b + c);
  double qc = b - a;
  int count = 0;
  if (fabs (qa) < 1e-12) {
    if (fabs (qb) > 1e-12) {
      double t = -qc / qb;
      if (t > 0.0 && t < 1.0)
        out_t[count++] = t;
    }
  } else {
    double disc = qb * qb - 4.0 * qa * qc;
    if (disc >= 0.0) {
      double sq = sqrt (disc);
      double t1 = (-qb + sq) / (2.0 * qa);
      double t2 = (-qb - sq) / (2.0 * qa);
      if (t1 > 0.0 && t1 < 1.0) out_t[count++] = t1;
      if (t2 > 0.0 && t2 < 1.0) out_t[count++] = t2;
    }
  }
  return count;
}

SplineRect
spline_cubic_bbox (SplinePoint p0, SplinePoint p1, SplinePoint p2, SplinePoint p3)
{
  double ts[6] = { 0.0, 1.0 };
  int n = 2;
  double ex[2];
  int nx = cubic_extrema_1d (p0.x, p1.x, p2.x, p3.x, ex);
  for (int i = 0; i < nx; i++) ts[n++] = ex[i];
  int ny = cubic_extrema_1d (p0.y, p1.y, p2.y, p3.y, ex);
  for (int i = 0; i < ny; i++) ts[n++] = ex[i];

  double minx = p0.x, maxx = p0.x, miny = p0.y, maxy = p0.y;
  for (int i = 0; i < n; i++) {
    SplinePoint pt = spline_eval_cubic (p0, p1, p2, p3, ts[i]);
    minx = MIN (minx, pt.x);
    maxx = MAX (maxx, pt.x);
    miny = MIN (miny, pt.y);
    maxy = MAX (maxy, pt.y);
  }
  return (SplineRect) { minx, miny, maxx - minx, maxy - miny };
}

double
spline_dist_point_segment (SplinePoint p, SplinePoint a, SplinePoint b)
{
  double dx = b.x - a.x;
  double dy = b.y - a.y;
  double l2 = dx * dx + dy * dy;
  if (l2 < 1e-12)
    return hypot (p.x - a.x, p.y - a.y);
  double t = CLAMP (((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0, 1.0);
  return hypot (p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}

double
spline_dist_point_cubic (SplinePoint p,
                         SplinePoint p0,
                         SplinePoint p1,
                         SplinePoint p2,
                         SplinePoint p3,
                         int samples,
                         double *out_t)
{
  double best_d = 1e30;
  double best_t = 0.0;
  SplinePoint prev = p0;
  for (int i = 1; i <= samples; i++) {
    double t = (double) i / samples;
    SplinePoint cur = spline_eval_cubic (p0, p1, p2, p3, t);
    double dx = cur.x - prev.x;
    double dy = cur.y - prev.y;
    double l2 = dx * dx + dy * dy;
    double d, local_t;
    if (l2 < 1e-12) {
      d = hypot (p.x - prev.x, p.y - prev.y);
      local_t = (double) (i - 1) / samples;
    } else {
      double frac = CLAMP (((p.x - prev.x) * dx + (p.y - prev.y) * dy) / l2, 0.0, 1.0);
      d = hypot (p.x - (prev.x + frac * dx), p.y - (prev.y + frac * dy));
      local_t = ((i - 1) + frac) / samples;
    }
    if (d < best_d) {
      best_d = d;
      best_t = local_t;
    }
    prev = cur;
  }
  if (out_t) *out_t = best_t;
  return best_d;
}

static SplinePoint
pt_lerp (SplinePoint a, SplinePoint b, double t)
{
  return (SplinePoint) { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t };
}

void
spline_split_cubic (SplinePoint p0,
                    SplinePoint p1,
                    SplinePoint p2,
                    SplinePoint p3,
                    double t,
                    SplinePoint left[4],
                    SplinePoint right[4])
{
  SplinePoint p01 = pt_lerp (p0, p1, t);
  SplinePoint p12 = pt_lerp (p1, p2, t);
  SplinePoint p23 = pt_lerp (p2, p3, t);
  SplinePoint p012 = pt_lerp (p01, p12, t);
  SplinePoint p123 = pt_lerp (p12, p23, t);
  SplinePoint p0123 = pt_lerp (p012, p123, t);
  left[0] = p0; left[1] = p01; left[2] = p012; left[3] = p0123;
  right[0] = p0123; right[1] = p123; right[2] = p23; right[3] = p3;
}

static double
vec_angle (double ux, double uy, double vx, double vy)
{
  double dot = ux * vx + uy * vy;
  double mag = hypot (ux, uy) * hypot (vx, vy);
  if (mag < 1e-12) return 0.0;
  double ang = acos (CLAMP (dot / mag, -1.0, 1.0));
  if (ux * vy - uy * vx < 0.0)
    ang = -ang;
  return ang;
}

GArray *
spline_arc_to_cubics (double x1,
                      double y1,
                      double rx,
                      double ry,
                      double phi_deg,
                      gboolean large_arc,
                      gboolean sweep,
                      double x2,
                      double y2)
{
  GArray *arr = g_array_new (FALSE, FALSE, sizeof (SplinePoint));
  if (fabs (x1 - x2) < 1e-9 && fabs (y1 - y2) < 1e-9)
    return arr;
  rx = fabs (rx);
  ry = fabs (ry);
  if (rx < 1e-9 || ry < 1e-9) {
    SplinePoint p1 = { x1, y1 }, p2 = { x2, y2 };
    g_array_append_val (arr, p1);
    g_array_append_val (arr, p2);
    g_array_append_val (arr, p2);
    return arr;
  }

  double phi = fmod (phi_deg, 360.0) * (M_PI / 180.0);
  double cphi = cos (phi), sphi = sin (phi);
  double dx2 = (x1 - x2) * 0.5, dy2 = (y1 - y2) * 0.5;
  double x1p = cphi * dx2 + sphi * dy2;
  double y1p = -sphi * dx2 + cphi * dy2;

  double rx2 = rx * rx, ry2 = ry * ry;
  double x1p2 = x1p * x1p, y1p2 = y1p * y1p;
  double lam = x1p2 / rx2 + y1p2 / ry2;
  if (lam > 1.0) {
    double s = sqrt (lam);
    rx *= s; ry *= s;
    rx2 = rx * rx; ry2 = ry * ry;
  }

  double sign = (large_arc == sweep) ? -1.0 : 1.0;
  double num = MAX (0.0, rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2);
  double den = rx2 * y1p2 + ry2 * x1p2;
  double coef = (den > 1e-12) ? sign * sqrt (num / den) : 0.0;
  double cxp = coef * (rx * y1p / ry);
  double cyp = coef * (-ry * x1p / rx);
  double cx = cphi * cxp - sphi * cyp + (x1 + x2) * 0.5;
  double cy = sphi * cxp + cphi * cyp + (y1 + y2) * 0.5;

  double ux = (x1p - cxp) / rx, uy = (y1p - cyp) / ry;
  double vx = (-x1p - cxp) / rx, vy = (-y1p - cyp) / ry;
  double theta1 = vec_angle (1.0, 0.0, ux, uy);
  double dtheta = vec_angle (ux, uy, vx, vy);
  if (!sweep && dtheta > 0.0) dtheta -= 2.0 * M_PI;
  else if (sweep && dtheta < 0.0) dtheta += 2.0 * M_PI;

  int segs = MAX (1, (int) ceil (fabs (dtheta) / (M_PI * 0.5)));
  double delta = dtheta / segs;
  double alpha = (4.0 / 3.0) * tan (delta * 0.25);

  double t = theta1;
  for (int i = 0; i < segs; i++) {
    double tn = t + delta;
    double ct = cos (t), st = sin (t);
    double ctn = cos (tn), stn = sin (tn);

    double p1x = cx + cphi * (rx * ct) - sphi * (ry * st);
    double p1y = cy + sphi * (rx * ct) + cphi * (ry * st);
    double d1x = cphi * (-rx * st) - sphi * (ry * ct);
    double d1y = sphi * (-rx * st) + cphi * (ry * ct);

    double p2x = cx + cphi * (rx * ctn) - sphi * (ry * stn);
    double p2y = cy + sphi * (rx * ctn) + cphi * (ry * stn);
    double d2x = cphi * (-rx * stn) - sphi * (ry * ctn);
    double d2y = sphi * (-rx * stn) + cphi * (ry * ctn);

    SplinePoint c1 = { p1x + alpha * d1x, p1y + alpha * d1y };
    SplinePoint c2 = { p2x - alpha * d2x, p2y - alpha * d2y };
    SplinePoint end = { p2x, p2y };
    g_array_append_val (arr, c1);
    g_array_append_val (arr, c2);
    g_array_append_val (arr, end);
    t = tn;
  }
  return arr;
}

static void
rdp_recurse (const SplinePoint *pts, guint start, guint end, double eps, gboolean *keep)
{
  if (end <= start + 1)
    return;
  double max_d = -1.0;
  guint idx = start;
  for (guint i = start + 1; i < end; i++) {
    double d = spline_dist_point_segment (pts[i], pts[start], pts[end]);
    if (d > max_d) {
      max_d = d;
      idx = i;
    }
  }
  if (max_d > eps) {
    keep[idx] = TRUE;
    rdp_recurse (pts, start, idx, eps, keep);
    rdp_recurse (pts, idx, end, eps, keep);
  }
}

GArray *
spline_rdp_simplify (const SplinePoint *pts, guint n_pts, double epsilon)
{
  GArray *out = g_array_new (FALSE, FALSE, sizeof (SplinePoint));
  if (n_pts == 0)
    return out;
  if (n_pts <= 2) {
    g_array_append_vals (out, pts, n_pts);
    return out;
  }
  g_autofree gboolean *keep = g_new0 (gboolean, n_pts);
  keep[0] = TRUE;
  keep[n_pts - 1] = TRUE;
  rdp_recurse (pts, 0, n_pts - 1, epsilon, keep);
  for (guint i = 0; i < n_pts; i++) {
    if (keep[i])
      g_array_append_val (out, pts[i]);
  }
  return out;
}

GArray *
spline_fit_smooth_bezier (const SplinePoint *pts, guint n_pts, double tension)
{
  GArray *nodes = g_array_new (FALSE, TRUE, sizeof (SplinePathNode));
  if (n_pts == 0)
    return nodes;
  for (guint i = 0; i < n_pts; i++) {
    SplinePathNode n = { 0 };
    n.x = pts[i].x;
    n.y = pts[i].y;
    n.smooth = (i > 0 && i + 1 < n_pts);
    if (n_pts > 1) {
      SplinePoint prev = (i > 0) ? pts[i - 1] : pts[0];
      SplinePoint next = (i + 1 < n_pts) ? pts[i + 1] : pts[n_pts - 1];
      double tx = (next.x - prev.x) * tension;
      double ty = (next.y - prev.y) * tension;
      if (i > 0) {
        n.has_in = TRUE;
        n.in_x = n.x - tx;
        n.in_y = n.y - ty;
      }
      if (i + 1 < n_pts) {
        n.has_out = TRUE;
        n.out_x = n.x + tx;
        n.out_y = n.y + ty;
      }
    }
    g_array_append_val (nodes, n);
  }
  return nodes;
}
