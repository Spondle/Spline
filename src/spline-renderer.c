#include "spline-renderer.h"

#include <math.h>
#include <pango/pangocairo.h>

#include "spline-geometry.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define ACCENT_R 0.208
#define ACCENT_G 0.518
#define ACCENT_B 0.894
#define GUIDE_R  0.878
#define GUIDE_G  0.106
#define GUIDE_B  0.141

void
spline_viewport_init (SplineViewport *vp)
{
  vp->zoom = 1.0;
  vp->pan_x = 40.0;
  vp->pan_y = 40.0;
}

void
spline_viewport_doc_to_screen (const SplineViewport *vp, double dx, double dy, double *sx, double *sy)
{
  if (sx) *sx = dx * vp->zoom + vp->pan_x;
  if (sy) *sy = dy * vp->zoom + vp->pan_y;
}

void
spline_viewport_screen_to_doc (const SplineViewport *vp, double sx, double sy, double *dx, double *dy)
{
  double z = vp->zoom > 1e-6 ? vp->zoom : 1.0;
  if (dx) *dx = (sx - vp->pan_x) / z;
  if (dy) *dy = (sy - vp->pan_y) / z;
}

void
spline_viewport_zoom_at (SplineViewport *vp, double new_zoom, double sx, double sy)
{
  new_zoom = CLAMP (new_zoom, 0.1, 16.0);
  double dx, dy;
  spline_viewport_screen_to_doc (vp, sx, sy, &dx, &dy);
  vp->zoom = new_zoom;
  vp->pan_x = sx - dx * vp->zoom;
  vp->pan_y = sy - dy * vp->zoom;
}

void
spline_viewport_fit (SplineViewport *vp, double doc_w, double doc_h, double view_w, double view_h, double margin)
{
  if (view_w <= 20.0 || view_h <= 20.0 || doc_w <= 0.0 || doc_h <= 0.0)
    return;
  double aw = MAX (40.0, view_w - margin * 2.0);
  double ah = MAX (40.0, view_h - margin * 2.0);
  vp->zoom = CLAMP (MIN (aw / doc_w, ah / doc_h), 0.1, 8.0);
  vp->pan_x = (view_w - doc_w * vp->zoom) * 0.5;
  vp->pan_y = (view_h - doc_h * vp->zoom) * 0.5;
}

SplineOverlayState *
spline_overlay_new (void)
{
  SplineOverlayState *ov = g_new0 (SplineOverlayState, 1);
  ov->selection = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  ov->guides = g_array_new (FALSE, FALSE, sizeof (SplineGuideLine));
  ov->pen_nodes = g_array_new (FALSE, TRUE, sizeof (SplinePathNode));
  ov->pencil_points = g_array_new (FALSE, FALSE, sizeof (SplinePoint));
  ov->selected_sp_idx = -1;
  ov->selected_node_idx = -1;
  return ov;
}

void
spline_overlay_free (SplineOverlayState *ov)
{
  if (!ov) return;
  g_clear_pointer (&ov->selection, g_hash_table_unref);
  g_free (ov->hover_id);
  g_clear_pointer (&ov->guides, g_array_unref);
  g_free (ov->editing_path_id);
  g_clear_pointer (&ov->pen_nodes, g_array_unref);
  g_clear_pointer (&ov->pencil_points, g_array_unref);
  g_free (ov->badge_text);
  g_free (ov);
}

gboolean
spline_renderer_combined_selection_bbox (const SplineDocument *doc,
                                         GHashTable *selection,
                                         SplineRect *out_bbox)
{
  if (!doc || !selection || g_hash_table_size (selection) == 0)
    return FALSE;
  gboolean has_bb = FALSE;
  SplineRect bb = { 0 };
  GHashTableIter iter;
  gpointer key;
  g_hash_table_iter_init (&iter, selection);
  while (g_hash_table_iter_next (&iter, &key, NULL)) {
    const SplineElement *el = spline_document_find_element (doc, (const char *) key);
    if (!el) continue;
    SplineRect eb = spline_element_world_bbox (el, NULL);
    bb = has_bb ? spline_rect_union (bb, eb) : eb;
    has_bb = TRUE;
  }
  if (has_bb && out_bbox) *out_bbox = bb;
  return has_bb;
}

void
spline_renderer_handle_positions (SplineRect bbox,
                                  const SplineViewport *vp,
                                  SplineHandlePos out_handles[9])
{
  double x1, y1, x2, y2;
  spline_viewport_doc_to_screen (vp, bbox.x, bbox.y, &x1, &y1);
  spline_viewport_doc_to_screen (vp, bbox.x + bbox.w, bbox.y + bbox.h, &x2, &y2);
  double cx = (x1 + x2) * 0.5, cy = (y1 + y2) * 0.5;
  out_handles[0] = (SplineHandlePos) { x1, y1 };        /* nw */
  out_handles[1] = (SplineHandlePos) { cx, y1 };        /* n */
  out_handles[2] = (SplineHandlePos) { x2, y1 };        /* ne */
  out_handles[3] = (SplineHandlePos) { x2, cy };        /* e */
  out_handles[4] = (SplineHandlePos) { x2, y2 };        /* se */
  out_handles[5] = (SplineHandlePos) { cx, y2 };        /* s */
  out_handles[6] = (SplineHandlePos) { x1, y2 };        /* sw */
  out_handles[7] = (SplineHandlePos) { x1, cy };        /* w */
  out_handles[8] = (SplineHandlePos) { cx, y1 - 24.0 }; /* rot */
}

static void
rounded_rect_path (cairo_t *cr, double x, double y, double w, double h, double rx, double ry)
{
  rx = CLAMP (rx, 0.0, w * 0.5);
  ry = CLAMP (ry > 0.0 ? ry : rx, 0.0, h * 0.5);
  if (rx < 0.1 && ry < 0.1) {
    cairo_rectangle (cr, x, y, w, h);
    return;
  }
  double k = 0.5522847498;
  double kx = rx * k, ky = ry * k;
  cairo_move_to (cr, x + rx, y);
  cairo_line_to (cr, x + w - rx, y);
  cairo_curve_to (cr, x + w - rx + kx, y, x + w, y + ry - ky, x + w, y + ry);
  cairo_line_to (cr, x + w, y + h - ry);
  cairo_curve_to (cr, x + w, y + h - ry + ky, x + w - rx + kx, y + h, x + w - rx, y + h);
  cairo_line_to (cr, x + rx, y + h);
  cairo_curve_to (cr, x + rx - kx, y + h, x, y + h - ry + ky, x, y + h - ry);
  cairo_line_to (cr, x, y + ry);
  cairo_curve_to (cr, x, y + ry - ky, x + rx - kx, y, x + rx, y);
  cairo_close_path (cr);
}

static void
emit_subpath (cairo_t *cr, const SplineSubPath *sp)
{
  guint n = sp->nodes->len;
  if (n == 0) return;
  SplinePathNode first = g_array_index (sp->nodes, SplinePathNode, 0);
  cairo_move_to (cr, first.x, first.y);
  guint segs = sp->closed ? n : (n - 1);
  for (guint i = 0; i < segs; i++) {
    SplinePathNode n0 = g_array_index (sp->nodes, SplinePathNode, i);
    SplinePathNode n1 = g_array_index (sp->nodes, SplinePathNode, (i + 1) % n);
    if (!n0.has_out && !n1.has_in) {
      cairo_line_to (cr, n1.x, n1.y);
    } else {
      double c1x = n0.has_out ? n0.out_x : n0.x;
      double c1y = n0.has_out ? n0.out_y : n0.y;
      double c2x = n1.has_in ? n1.in_x : n1.x;
      double c2y = n1.has_in ? n1.in_y : n1.y;
      cairo_curve_to (cr, c1x, c1y, c2x, c2y, n1.x, n1.y);
    }
  }
  if (sp->closed)
    cairo_close_path (cr);
}

static gboolean
apply_fill_source (cairo_t *cr, const SplineStyle *st, SplineRect lb)
{
  if (st->fill.kind == SPLINE_FILL_NONE)
    return FALSE;
  if (st->fill.kind == SPLINE_FILL_SOLID) {
    SplineColor c = st->fill.color;
    cairo_set_source_rgba (cr, c.r, c.g, c.b, c.a);
    return TRUE;
  }
  double bw = MAX (1.0, lb.w), bh = MAX (1.0, lb.h);
  if (st->fill.kind == SPLINE_FILL_LINEAR) {
    double rad = st->fill.linear.angle * (M_PI / 180.0);
    double dx = cos (rad) * 0.5, dy = sin (rad) * 0.5;
    cairo_pattern_t *pat = cairo_pattern_create_linear (
        lb.x + (0.5 - dx) * bw, lb.y + (0.5 - dy) * bh,
        lb.x + (0.5 + dx) * bw, lb.y + (0.5 + dy) * bh);
    for (guint i = 0; i < st->fill.linear.stops->len; i++) {
      SplineGradStop s = g_array_index (st->fill.linear.stops, SplineGradStop, i);
      cairo_pattern_add_color_stop_rgba (pat, s.offset, s.color.r, s.color.g, s.color.b, s.color.a);
    }
    cairo_set_source (cr, pat);
    cairo_pattern_destroy (pat);
    return TRUE;
  }
  if (st->fill.kind == SPLINE_FILL_RADIAL) {
    double cx = lb.x + st->fill.radial.cx * bw;
    double cy = lb.y + st->fill.radial.cy * bh;
    double r = MAX (1.0, st->fill.radial.r * MAX (bw, bh));
    cairo_pattern_t *pat = cairo_pattern_create_radial (cx, cy, 0.0, cx, cy, r);
    for (guint i = 0; i < st->fill.radial.stops->len; i++) {
      SplineGradStop s = g_array_index (st->fill.radial.stops, SplineGradStop, i);
      cairo_pattern_add_color_stop_rgba (pat, s.offset, s.color.r, s.color.g, s.color.b, s.color.a);
    }
    cairo_set_source (cr, pat);
    cairo_pattern_destroy (pat);
    return TRUE;
  }
  return FALSE;
}

static gboolean
apply_stroke_style (cairo_t *cr, const SplineStyle *st)
{
  const SplineStrokeStyle *sk = &st->stroke;
  if (!sk->enabled || sk->width <= 0.0)
    return FALSE;
  cairo_set_source_rgba (cr, sk->color.r, sk->color.g, sk->color.b, sk->color.a * sk->opacity);
  cairo_set_line_width (cr, sk->width);
  cairo_set_line_cap (cr,
                      sk->linecap == SPLINE_CAP_BUTT ? CAIRO_LINE_CAP_BUTT :
                      sk->linecap == SPLINE_CAP_SQUARE ? CAIRO_LINE_CAP_SQUARE :
                                                         CAIRO_LINE_CAP_ROUND);
  cairo_set_line_join (cr,
                       sk->linejoin == SPLINE_JOIN_MITER ? CAIRO_LINE_JOIN_MITER :
                       sk->linejoin == SPLINE_JOIN_BEVEL ? CAIRO_LINE_JOIN_BEVEL :
                                                           CAIRO_LINE_JOIN_ROUND);
  double scale = MAX (0.6, sk->width * 0.5);
  if (sk->dash_preset == SPLINE_DASH_DASHED) {
    double d[2] = { 10.0 * scale, 6.0 * scale };
    cairo_set_dash (cr, d, 2, 0.0);
  } else if (sk->dash_preset == SPLINE_DASH_DOTTED) {
    double d[2] = { 2.0 * scale, 5.0 * scale };
    cairo_set_dash (cr, d, 2, 0.0);
  } else if (sk->dash_preset == SPLINE_DASH_DASH_DOT) {
    double d[4] = { 10.0 * scale, 5.0 * scale, 2.0 * scale, 5.0 * scale };
    cairo_set_dash (cr, d, 4, 0.0);
  } else {
    cairo_set_dash (cr, NULL, 0, 0.0);
  }
  return TRUE;
}

static void
draw_marker (cairo_t *cr,
             SplineMarkerType mtype,
             double tip_x,
             double tip_y,
             double angle,
             double stroke_w,
             SplineColor col,
             double alpha)
{
  if (mtype == SPLINE_MARKER_NONE) return;
  double sz = MAX (5.0, stroke_w * 2.8);
  cairo_save (cr);
  cairo_translate (cr, tip_x, tip_y);
  cairo_rotate (cr, angle);
  cairo_set_source_rgba (cr, col.r, col.g, col.b, col.a * alpha);
  if (mtype == SPLINE_MARKER_ARROW) {
    cairo_move_to (cr, sz * 0.4, 0.0);
    cairo_line_to (cr, -sz * 0.8, -sz * 0.48);
    cairo_line_to (cr, -sz * 0.55, 0.0);
    cairo_line_to (cr, -sz * 0.8, sz * 0.48);
    cairo_close_path (cr);
    cairo_fill (cr);
  } else if (mtype == SPLINE_MARKER_DOT) {
    cairo_arc (cr, 0.0, 0.0, sz * 0.42, 0.0, 2.0 * M_PI);
    cairo_fill (cr);
  } else if (mtype == SPLINE_MARKER_DIAMOND) {
    cairo_move_to (cr, sz * 0.55, 0.0);
    cairo_line_to (cr, 0.0, -sz * 0.42);
    cairo_line_to (cr, -sz * 0.55, 0.0);
    cairo_line_to (cr, 0.0, sz * 0.42);
    cairo_close_path (cr);
    cairo_fill (cr);
  }
  cairo_restore (cr);
}

static void
draw_element (cairo_t *cr, const SplineElement *el)
{
  if (!el->visible) return;
  cairo_save (cr);

  SplineTransform tf = spline_element_get_transform (el);
  if (!spline_transform_is_identity (tf)) {
    cairo_matrix_t cm = { tf.a, tf.b, tf.c, tf.d, tf.e, tf.f };
    cairo_transform (cr, &cm);
  }

  gboolean use_group = el->style.opacity < 0.999;
  if (use_group)
    cairo_push_group (cr);

  if (el->type == SPLINE_ELEM_GROUP) {
    for (guint i = 0; i < el->data.group.children->len; i++)
      draw_element (cr, g_ptr_array_index (el->data.group.children, i));
  } else if (el->type == SPLINE_ELEM_TEXT) {
    PangoLayout *layout = pango_cairo_create_layout (cr);
    PangoFontDescription *desc = pango_font_description_new ();
    pango_font_description_set_family (desc, el->data.text.font_family ? el->data.text.font_family : "Cantarell");
    pango_font_description_set_absolute_size (desc, MAX (1.0, el->data.text.font_size) * PANGO_SCALE);
    pango_font_description_set_weight (desc, el->data.text.bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
    pango_font_description_set_style (desc, el->data.text.italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
    pango_layout_set_font_description (layout, desc);
    pango_layout_set_alignment (layout,
                                el->data.text.align == SPLINE_TEXT_CENTER ? PANGO_ALIGN_CENTER :
                                el->data.text.align == SPLINE_TEXT_RIGHT  ? PANGO_ALIGN_RIGHT :
                                                                            PANGO_ALIGN_LEFT);
    pango_layout_set_text (layout, el->data.text.text ? el->data.text.text : "", -1);
    PangoRectangle logical;
    pango_layout_get_pixel_extents (layout, NULL, &logical);
    double dx = el->data.text.x;
    if (el->data.text.align == SPLINE_TEXT_CENTER) dx -= logical.width * 0.5;
    else if (el->data.text.align == SPLINE_TEXT_RIGHT) dx -= logical.width;
    double dy = el->data.text.y - el->data.text.font_size * 0.85;

    cairo_move_to (cr, dx, dy);
    pango_cairo_layout_path (cr, layout);
    SplineRect lb = spline_element_local_bbox (el);
    if (apply_fill_source (cr, &el->style, lb))
      cairo_fill_preserve (cr);
    if (apply_stroke_style (cr, &el->style))
      cairo_stroke (cr);
    else
      cairo_new_path (cr);

    pango_font_description_free (desc);
    g_object_unref (layout);
  } else {
    cairo_new_path (cr);
    if (el->type == SPLINE_ELEM_RECT) {
      SplineRect b = spline_element_local_bbox (el);
      rounded_rect_path (cr, b.x, b.y, b.w, b.h, el->data.rect.rx, el->data.rect.ry);
    } else if (el->type == SPLINE_ELEM_ELLIPSE) {
      cairo_save (cr);
      cairo_translate (cr, el->data.ellipse.cx, el->data.ellipse.cy);
      cairo_scale (cr, MAX (0.5, fabs (el->data.ellipse.rx)), MAX (0.5, fabs (el->data.ellipse.ry)));
      cairo_arc (cr, 0.0, 0.0, 1.0, 0.0, 2.0 * M_PI);
      cairo_close_path (cr);
      cairo_restore (cr);
    } else if (el->type == SPLINE_ELEM_LINE) {
      cairo_move_to (cr, el->data.line.x1, el->data.line.y1);
      cairo_line_to (cr, el->data.line.x2, el->data.line.y2);
    } else if (el->type == SPLINE_ELEM_POLYGON) {
      g_autoptr (GArray) pts = spline_polygon_compute_vertices (el);
      if (pts->len > 0) {
        SplinePoint p0 = g_array_index (pts, SplinePoint, 0);
        cairo_move_to (cr, p0.x, p0.y);
        for (guint i = 1; i < pts->len; i++) {
          SplinePoint p = g_array_index (pts, SplinePoint, i);
          cairo_line_to (cr, p.x, p.y);
        }
        cairo_close_path (cr);
      }
    } else if (el->type == SPLINE_ELEM_PATH) {
      for (guint s = 0; s < el->data.path.subpaths->len; s++)
        emit_subpath (cr, g_ptr_array_index (el->data.path.subpaths, s));
    }

    SplineRect lb = spline_element_local_bbox (el);
    if (el->type != SPLINE_ELEM_LINE && apply_fill_source (cr, &el->style, lb))
      cairo_fill_preserve (cr);
    if (apply_stroke_style (cr, &el->style))
      cairo_stroke (cr);
    else
      cairo_new_path (cr);

    /* Markers */
    const SplineStrokeStyle *sk = &el->style.stroke;
    if (sk->enabled && (sk->marker_start != SPLINE_MARKER_NONE || sk->marker_end != SPLINE_MARKER_NONE)) {
      if (el->type == SPLINE_ELEM_LINE) {
        double ang = atan2 (el->data.line.y2 - el->data.line.y1, el->data.line.x2 - el->data.line.x1);
        draw_marker (cr, sk->marker_start, el->data.line.x1, el->data.line.y1, ang + M_PI, sk->width, sk->color, sk->opacity);
        draw_marker (cr, sk->marker_end, el->data.line.x2, el->data.line.y2, ang, sk->width, sk->color, sk->opacity);
      } else if (el->type == SPLINE_ELEM_PATH) {
        for (guint s = 0; s < el->data.path.subpaths->len; s++) {
          const SplineSubPath *sp = g_ptr_array_index (el->data.path.subpaths, s);
          if (sp->closed || sp->nodes->len < 2) continue;
          SplinePathNode n0 = g_array_index (sp->nodes, SplinePathNode, 0);
          SplinePathNode n1 = g_array_index (sp->nodes, SplinePathNode, 1);
          double tx0 = n0.has_out ? n0.out_x : n1.x;
          double ty0 = n0.has_out ? n0.out_y : n1.y;
          draw_marker (cr, sk->marker_start, n0.x, n0.y, atan2 (n0.y - ty0, n0.x - tx0), sk->width, sk->color, sk->opacity);
          SplinePathNode na = g_array_index (sp->nodes, SplinePathNode, sp->nodes->len - 2);
          SplinePathNode nb = g_array_index (sp->nodes, SplinePathNode, sp->nodes->len - 1);
          double tx1 = nb.has_in ? nb.in_x : na.x;
          double ty1 = nb.has_in ? nb.in_y : na.y;
          draw_marker (cr, sk->marker_end, nb.x, nb.y, atan2 (nb.y - ty1, nb.x - tx1), sk->width, sk->color, sk->opacity);
        }
      }
    }
  }

  if (use_group) {
    cairo_pop_group_to_source (cr);
    cairo_paint_with_alpha (cr, el->style.opacity);
  }
  cairo_restore (cr);
}

void
spline_renderer_draw_document (cairo_t *cr, const SplineDocument *doc, const char *bg_override)
{
  const char *bg = bg_override ? bg_override : doc->background;
  if (bg && g_strcmp0 (bg, "transparent") != 0) {
    SplineColor c;
    if (spline_color_from_svg (bg, &c)) {
      cairo_set_source_rgba (cr, c.r, c.g, c.b, c.a);
      cairo_paint (cr);
    }
  }
  for (guint li = 0; li < doc->layers->len; li++) {
    const SplineLayer *l = g_ptr_array_index (doc->layers, li);
    if (!l->visible) continue;
    for (guint ei = 0; ei < l->children->len; ei++)
      draw_element (cr, g_ptr_array_index (l->children, ei));
  }
}

static void
draw_checkerboard (cairo_t *cr, double x, double y, double w, double h, gboolean dark_mode)
{
  double c1r = dark_mode ? 0.19 : 0.98, c1g = dark_mode ? 0.19 : 0.98, c1b = dark_mode ? 0.21 : 0.99;
  double c2r = dark_mode ? 0.23 : 0.90, c2g = dark_mode ? 0.23 : 0.91, c2b = dark_mode ? 0.25 : 0.93;
  int tile = 12;
  cairo_surface_t *pat_surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, tile * 2, tile * 2);
  cairo_t *pcr = cairo_create (pat_surf);
  cairo_set_source_rgb (pcr, c1r, c1g, c1b);
  cairo_paint (pcr);
  cairo_set_source_rgb (pcr, c2r, c2g, c2b);
  cairo_rectangle (pcr, 0, 0, tile, tile);
  cairo_rectangle (pcr, tile, tile, tile, tile);
  cairo_fill (pcr);
  cairo_destroy (pcr);

  cairo_pattern_t *pat = cairo_pattern_create_for_surface (pat_surf);
  cairo_pattern_set_extend (pat, CAIRO_EXTEND_REPEAT);
  cairo_set_source (cr, pat);
  cairo_rectangle (cr, x, y, w, h);
  cairo_fill (cr);
  cairo_pattern_destroy (pat);
  cairo_surface_destroy (pat_surf);
}

static void
draw_badge (cairo_t *cr, double x, double y, const char *text)
{
  cairo_save (cr);
  cairo_select_font_face (cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
  cairo_set_font_size (cr, 11.0);
  cairo_text_extents_t ext;
  cairo_text_extents (cr, text, &ext);
  double pw = ext.width + 12.0, ph = 20.0;
  rounded_rect_path (cr, x, y, pw, ph, 6.0, 6.0);
  cairo_set_source_rgba (cr, 0.14, 0.14, 0.17, 0.88);
  cairo_fill (cr);
  cairo_set_source_rgb (cr, 1.0, 1.0, 1.0);
  cairo_move_to (cr, x + 6.0, y + 14.0);
  cairo_show_text (cr, text);
  cairo_restore (cr);
}

void
spline_renderer_draw_workspace (cairo_t *cr,
                                int width,
                                int height,
                                const SplineDocument *doc,
                                const SplineViewport *vp,
                                const SplineOverlayState *ov,
                                gboolean dark_mode)
{
  (void) width;
  (void) height;
  if (dark_mode) cairo_set_source_rgb (cr, 0.118, 0.118, 0.133);
  else cairo_set_source_rgb (cr, 0.922, 0.925, 0.937);
  cairo_paint (cr);

  double ax, ay;
  spline_viewport_doc_to_screen (vp, 0.0, 0.0, &ax, &ay);
  double aw = doc->width * vp->zoom, ah = doc->height * vp->zoom;

  const double pads[3] = { 10.0, 5.0, 2.0 };
  const double alphas[3] = { 0.04, 0.07, 0.10 };
  for (int i = 0; i < 3; i++) {
    cairo_set_source_rgba (cr, 0.0, 0.0, 0.0, alphas[i]);
    cairo_rectangle (cr, ax - pads[i] * 0.5, ay - pads[i] * 0.3 + 3.0, aw + pads[i], ah + pads[i]);
    cairo_fill (cr);
  }

  cairo_save (cr);
  cairo_rectangle (cr, ax, ay, aw, ah);
  cairo_clip (cr);

  if (!doc->background || g_strcmp0 (doc->background, "transparent") == 0)
    draw_checkerboard (cr, ax, ay, aw, ah, dark_mode);

  cairo_save (cr);
  cairo_translate (cr, vp->pan_x, vp->pan_y);
  cairo_scale (cr, vp->zoom, vp->zoom);
  spline_renderer_draw_document (cr, doc, NULL);
  cairo_restore (cr);

  if (doc->show_grid && doc->grid_size > 0.0) {
    double step = doc->grid_size;
    while (step * vp->zoom < 10.0) step *= 2.0;
    cairo_set_line_width (cr, 1.0);
    if (dark_mode) cairo_set_source_rgba (cr, 1.0, 1.0, 1.0, 0.10);
    else cairo_set_source_rgba (cr, 0.0, 0.0, 0.0, 0.08);
    for (double gx = step; gx < doc->width; gx += step) {
      double sx, dummy;
      spline_viewport_doc_to_screen (vp, gx, 0.0, &sx, &dummy);
      cairo_move_to (cr, floor (sx) + 0.5, ay);
      cairo_line_to (cr, floor (sx) + 0.5, ay + ah);
    }
    for (double gy = step; gy < doc->height; gy += step) {
      double dummy, sy;
      spline_viewport_doc_to_screen (vp, 0.0, gy, &dummy, &sy);
      cairo_move_to (cr, ax, floor (sy) + 0.5);
      cairo_line_to (cr, ax + aw, floor (sy) + 0.5);
    }
    cairo_stroke (cr);
  }
  cairo_restore (cr);

  cairo_set_source_rgba (cr, 0.0, 0.0, 0.0, dark_mode ? 0.45 : 0.25);
  cairo_set_line_width (cr, 1.0);
  cairo_rectangle (cr, ax + 0.5, ay + 0.5, MAX (1.0, aw - 1.0), MAX (1.0, ah - 1.0));
  cairo_stroke (cr);

  if (!ov) return;

  /* Smart alignment guides */
  if (ov->guides && ov->guides->len > 0) {
    cairo_save (cr);
    cairo_set_source_rgba (cr, GUIDE_R, GUIDE_G, GUIDE_B, 0.9);
    cairo_set_line_width (cr, 1.0);
    double dash[2] = { 4.0, 3.0 };
    cairo_set_dash (cr, dash, 2, 0.0);
    for (guint i = 0; i < ov->guides->len; i++) {
      SplineGuideLine g = g_array_index (ov->guides, SplineGuideLine, i);
      double x1, y1, x2, y2;
      if (g.orientation == 'v') {
        spline_viewport_doc_to_screen (vp, g.pos, g.start, &x1, &y1);
        spline_viewport_doc_to_screen (vp, g.pos, g.end, &x2, &y2);
      } else {
        spline_viewport_doc_to_screen (vp, g.start, g.pos, &x1, &y1);
        spline_viewport_doc_to_screen (vp, g.end, g.pos, &x2, &y2);
      }
      cairo_move_to (cr, x1, y1);
      cairo_line_to (cr, x2, y2);
    }
    cairo_stroke (cr);
    cairo_restore (cr);
  }

  /* Hover outline */
  if (ov->hover_id && (!ov->selection || !g_hash_table_contains (ov->selection, ov->hover_id))) {
    const SplineElement *hel = spline_document_find_element (doc, ov->hover_id);
    if (hel) {
      SplineRect hb = spline_element_world_bbox (hel, NULL);
      double sx1, sy1, sx2, sy2;
      spline_viewport_doc_to_screen (vp, hb.x, hb.y, &sx1, &sy1);
      spline_viewport_doc_to_screen (vp, hb.x + hb.w, hb.y + hb.h, &sx2, &sy2);
      cairo_set_source_rgba (cr, ACCENT_R, ACCENT_G, ACCENT_B, 0.45);
      cairo_set_line_width (cr, 1.2);
      cairo_rectangle (cr, sx1, sy1, sx2 - sx1, sy2 - sy1);
      cairo_stroke (cr);
    }
  }

  /* Node edit overlay OR Selection transform handles */
  if (ov->active_tool == SPLINE_TOOL_NODE && ov->editing_path_id) {
    const SplineElement *pel = spline_document_find_element (doc, ov->editing_path_id);
    if (pel && pel->type == SPLINE_ELEM_PATH) {
      SplineTransform tf = spline_element_get_transform (pel);
      cairo_save (cr);
      cairo_save (cr);
      cairo_translate (cr, vp->pan_x, vp->pan_y);
      cairo_scale (cr, vp->zoom, vp->zoom);
      if (!spline_transform_is_identity (tf)) {
        cairo_matrix_t cm = { tf.a, tf.b, tf.c, tf.d, tf.e, tf.f };
        cairo_transform (cr, &cm);
      }
      for (guint s = 0; s < pel->data.path.subpaths->len; s++)
        emit_subpath (cr, g_ptr_array_index (pel->data.path.subpaths, s));
      cairo_restore (cr);
      cairo_set_source_rgba (cr, ACCENT_R, ACCENT_G, ACCENT_B, 0.85);
      cairo_set_line_width (cr, 1.4);
      cairo_stroke (cr);

      for (guint s = 0; s < pel->data.path.subpaths->len; s++) {
        const SplineSubPath *sp = g_ptr_array_index (pel->data.path.subpaths, s);
        for (guint i = 0; i < sp->nodes->len; i++) {
          SplinePathNode nd = g_array_index (sp->nodes, SplinePathNode, i);
          double dx, dy, sx, sy;
          spline_transform_apply (tf, nd.x, nd.y, &dx, &dy);
          spline_viewport_doc_to_screen (vp, dx, dy, &sx, &sy);
          gboolean is_sel = ((int) s == ov->selected_sp_idx && (int) i == ov->selected_node_idx);

          for (int h = 0; h < 2; h++) {
            gboolean has = (h == 0) ? nd.has_in : nd.has_out;
            if (!has) continue;
            double hx = (h == 0) ? nd.in_x : nd.out_x;
            double hy = (h == 0) ? nd.in_y : nd.out_y;
            double hdx, hdy, hsx, hsy;
            spline_transform_apply (tf, hx, hy, &hdx, &hdy);
            spline_viewport_doc_to_screen (vp, hdx, hdy, &hsx, &hsy);
            cairo_set_source_rgba (cr, 0.45, 0.45, 0.50, 0.8);
            cairo_set_line_width (cr, 1.0);
            cairo_move_to (cr, sx, sy);
            cairo_line_to (cr, hsx, hsy);
            cairo_stroke (cr);
            cairo_arc (cr, hsx, hsy, 3.8, 0.0, 2.0 * M_PI);
            cairo_set_source_rgb (cr, 1.0, 1.0, 1.0);
            cairo_fill_preserve (cr);
            cairo_set_source_rgb (cr, ACCENT_R, ACCENT_G, ACCENT_B);
            cairo_set_line_width (cr, 1.3);
            cairo_stroke (cr);
          }

          if (nd.smooth) cairo_arc (cr, sx, sy, 4.8, 0.0, 2.0 * M_PI);
          else cairo_rectangle (cr, sx - 4.2, sy - 4.2, 8.4, 8.4);
          if (is_sel) cairo_set_source_rgb (cr, ACCENT_R, ACCENT_G, ACCENT_B);
          else cairo_set_source_rgb (cr, 1.0, 1.0, 1.0);
          cairo_fill_preserve (cr);
          cairo_set_source_rgb (cr, ACCENT_R, ACCENT_G, ACCENT_B);
          cairo_set_line_width (cr, 1.6);
          cairo_stroke (cr);
        }
      }
      cairo_restore (cr);
    }
  } else {
    SplineRect sel_bb;
    if (spline_renderer_combined_selection_bbox (doc, ov->selection, &sel_bb)) {
      SplineHandlePos h[9];
      spline_renderer_handle_positions (sel_bb, vp, h);
      cairo_save (cr);
      cairo_set_source_rgba (cr, ACCENT_R, ACCENT_G, ACCENT_B, 0.92);
      cairo_set_line_width (cr, 1.4);
      cairo_rectangle (cr, h[0].x, h[0].y, h[4].x - h[0].x, h[4].y - h[0].y);
      cairo_stroke (cr);

      cairo_move_to (cr, h[1].x, h[1].y);
      cairo_line_to (cr, h[8].x, h[8].y);
      cairo_stroke (cr);

      cairo_arc (cr, h[8].x, h[8].y, 5.0, 0.0, 2.0 * M_PI);
      cairo_set_source_rgb (cr, 1.0, 1.0, 1.0);
      cairo_fill_preserve (cr);
      cairo_set_source_rgb (cr, ACCENT_R, ACCENT_G, ACCENT_B);
      cairo_set_line_width (cr, 1.6);
      cairo_stroke (cr);

      for (int i = 0; i < 8; i++) {
        cairo_rectangle (cr, h[i].x - 4.0, h[i].y - 4.0, 8.0, 8.0);
        cairo_set_source_rgb (cr, 1.0, 1.0, 1.0);
        cairo_fill_preserve (cr);
        cairo_set_source_rgb (cr, ACCENT_R, ACCENT_G, ACCENT_B);
        cairo_set_line_width (cr, 1.5);
        cairo_stroke (cr);
      }
      cairo_restore (cr);
    }
  }

  /* Pen preview */
  if (ov->pen_nodes && ov->pen_nodes->len > 0) {
    cairo_save (cr);
    SplineSubPath tmp = { .nodes = ov->pen_nodes, .closed = FALSE };
    cairo_save (cr);
    cairo_translate (cr, vp->pan_x, vp->pan_y);
    cairo_scale (cr, vp->zoom, vp->zoom);
    emit_subpath (cr, &tmp);
    cairo_restore (cr);
    cairo_set_source_rgba (cr, ACCENT_R, ACCENT_G, ACCENT_B, 0.9);
    cairo_set_line_width (cr, 1.6);
    cairo_stroke (cr);

    for (guint i = 0; i < ov->pen_nodes->len; i++) {
      SplinePathNode nd = g_array_index (ov->pen_nodes, SplinePathNode, i);
      double sx, sy;
      spline_viewport_doc_to_screen (vp, nd.x, nd.y, &sx, &sy);
      if (nd.has_out) {
        double ox, oy;
        spline_viewport_doc_to_screen (vp, nd.out_x, nd.out_y, &ox, &oy);
        cairo_set_source_rgba (cr, 0.4, 0.4, 0.45, 0.8);
        cairo_set_line_width (cr, 1.0);
        cairo_move_to (cr, sx, sy);
        cairo_line_to (cr, ox, oy);
        cairo_stroke (cr);
        cairo_arc (cr, ox, oy, 3.5, 0.0, 2.0 * M_PI);
        cairo_set_source_rgb (cr, 1.0, 1.0, 1.0);
        cairo_fill_preserve (cr);
        cairo_set_source_rgb (cr, ACCENT_R, ACCENT_G, ACCENT_B);
        cairo_stroke (cr);
      }
      if (i == 0 && ov->pen_close_hover) {
        cairo_arc (cr, sx, sy, 7.0, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba (cr, ACCENT_R, ACCENT_G, ACCENT_B, 0.35);
        cairo_fill (cr);
      }
      cairo_rectangle (cr, sx - 4.0, sy - 4.0, 8.0, 8.0);
      cairo_set_source_rgb (cr, 1.0, 1.0, 1.0);
      cairo_fill_preserve (cr);
      cairo_set_source_rgb (cr, ACCENT_R, ACCENT_G, ACCENT_B);
      cairo_set_line_width (cr, 1.5);
      cairo_stroke (cr);
    }

    if (ov->has_pen_cursor) {
      SplinePathNode last = g_array_index (ov->pen_nodes, SplinePathNode, ov->pen_nodes->len - 1);
      double lx, ly, cx, cy;
      spline_viewport_doc_to_screen (vp, last.x, last.y, &lx, &ly);
      spline_viewport_doc_to_screen (vp, ov->pen_cursor_doc.x, ov->pen_cursor_doc.y, &cx, &cy);
      cairo_set_source_rgba (cr, ACCENT_R, ACCENT_G, ACCENT_B, 0.55);
      cairo_set_line_width (cr, 1.2);
      double dash[2] = { 4.0, 4.0 };
      cairo_set_dash (cr, dash, 2, 0.0);
      cairo_move_to (cr, lx, ly);
      cairo_line_to (cr, cx, cy);
      cairo_stroke (cr);
    }
    cairo_restore (cr);
  }

  /* Pencil live stroke */
  if (ov->pencil_points && ov->pencil_points->len >= 2) {
    cairo_save (cr);
    cairo_set_source_rgba (cr, ACCENT_R, ACCENT_G, ACCENT_B, 0.85);
    cairo_set_line_width (cr, 2.0);
    SplinePoint p0 = g_array_index (ov->pencil_points, SplinePoint, 0);
    double sx, sy;
    spline_viewport_doc_to_screen (vp, p0.x, p0.y, &sx, &sy);
    cairo_move_to (cr, sx, sy);
    for (guint i = 1; i < ov->pencil_points->len; i++) {
      SplinePoint p = g_array_index (ov->pencil_points, SplinePoint, i);
      spline_viewport_doc_to_screen (vp, p.x, p.y, &sx, &sy);
      cairo_line_to (cr, sx, sy);
    }
    cairo_stroke (cr);
    cairo_restore (cr);
  }

  /* Marquee */
  if (ov->has_marquee) {
    SplineRect r = spline_rect_normalize (ov->marquee_rect);
    double sx1, sy1, sx2, sy2;
    spline_viewport_doc_to_screen (vp, r.x, r.y, &sx1, &sy1);
    spline_viewport_doc_to_screen (vp, r.x + r.w, r.y + r.h, &sx2, &sy2);
    cairo_save (cr);
    cairo_set_source_rgba (cr, ACCENT_R, ACCENT_G, ACCENT_B, 0.14);
    cairo_rectangle (cr, sx1, sy1, sx2 - sx1, sy2 - sy1);
    cairo_fill_preserve (cr);
    cairo_set_source_rgba (cr, ACCENT_R, ACCENT_G, ACCENT_B, 0.85);
    cairo_set_line_width (cr, 1.0);
    double dash[2] = { 4.0, 3.0 };
    cairo_set_dash (cr, dash, 2, 0.0);
    cairo_stroke (cr);
    cairo_restore (cr);
  }

  if (ov->badge_text && *ov->badge_text) {
    double bx, by;
    spline_viewport_doc_to_screen (vp, ov->badge_pos_doc.x, ov->badge_pos_doc.y, &bx, &by);
    draw_badge (cr, bx + 12.0, by + 18.0, ov->badge_text);
  }
}
