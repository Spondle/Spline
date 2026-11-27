#pragma once

#include "spline-types.h"

G_BEGIN_DECLS

/* Rect helpers */
SplineRect spline_rect_normalize (SplineRect r);
SplineRect spline_rect_union (SplineRect a, SplineRect b);
gboolean   spline_rect_intersects (SplineRect a, SplineRect b);
gboolean   spline_rect_contains (SplineRect r, double x, double y, double margin);
SplineRect spline_rect_expanded (SplineRect r, double pad);

/* Transform2D helpers */
SplineTransform spline_transform_identity (void);
SplineTransform spline_transform_translate (double tx, double ty);
SplineTransform spline_transform_scale (double sx, double sy, double cx, double cy);
SplineTransform spline_transform_rotate (double deg, double cx, double cy);
SplineTransform spline_transform_skew_x (double deg);
SplineTransform spline_transform_skew_y (double deg);
SplineTransform spline_transform_multiply (SplineTransform a, SplineTransform b);
SplineTransform spline_transform_invert (SplineTransform tf);
void            spline_transform_apply (SplineTransform tf, double x, double y, double *ox, double *oy);
SplineRect      spline_transform_apply_rect (SplineTransform tf, SplineRect r);
gboolean        spline_transform_is_identity (SplineTransform tf);
SplineTransform spline_transform_from_svg (const char *str);
char *          spline_transform_to_svg (SplineTransform tf);

/* Color helpers */
SplineColor spline_color_from_hex (const char *hex);
gboolean    spline_color_from_svg (const char *str, SplineColor *out);
void        spline_color_to_hex (SplineColor c, gboolean include_alpha, char *buf, gsize buf_len);

/* Cubic Bezier & Path helpers */
SplinePoint spline_eval_cubic (SplinePoint p0, SplinePoint p1, SplinePoint p2, SplinePoint p3, double t);
SplineRect  spline_cubic_bbox (SplinePoint p0, SplinePoint p1, SplinePoint p2, SplinePoint p3);
double      spline_dist_point_segment (SplinePoint p, SplinePoint a, SplinePoint b);
double      spline_dist_point_cubic (SplinePoint p,
                                     SplinePoint p0,
                                     SplinePoint p1,
                                     SplinePoint p2,
                                     SplinePoint p3,
                                     int samples,
                                     double *out_t);
void        spline_split_cubic (SplinePoint p0,
                                SplinePoint p1,
                                SplinePoint p2,
                                SplinePoint p3,
                                double t,
                                SplinePoint left[4],
                                SplinePoint right[4]);
GArray *    spline_arc_to_cubics (double x1,
                                  double y1,
                                  double rx,
                                  double ry,
                                  double phi_deg,
                                  gboolean large_arc,
                                  gboolean sweep,
                                  double x2,
                                  double y2); /* element: SplinePoint[3] flattened -> 3*k SplinePoints */
GArray *    spline_rdp_simplify (const SplinePoint *pts, guint n_pts, double epsilon);
GArray *    spline_fit_smooth_bezier (const SplinePoint *pts, guint n_pts, double tension); /* SplinePathNode */

G_END_DECLS
