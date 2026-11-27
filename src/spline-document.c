#include "spline-document.h"

#include <math.h>
#include <pango/pangocairo.h>
#include <string.h>

#include "spline-geometry.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MAX_UNDO_DEPTH 80

typedef struct {
  double width;
  double height;
  char *background;
  GPtrArray *layers;
  char *active_layer_id;
  double grid_size;
  gboolean show_grid;
  gboolean snap_to_grid;
  gboolean snap_to_objects;
  int id_counter;
  char *label;
  char *coalesce_key;
  gint64 timestamp_us;
} HistorySnapshot;

static void
history_snapshot_free (gpointer ptr)
{
  HistorySnapshot *s = ptr;
  if (!s) return;
  g_free (s->background);
  g_clear_pointer (&s->layers, g_ptr_array_unref);
  g_free (s->active_layer_id);
  g_free (s->label);
  g_free (s->coalesce_key);
  g_free (s);
}

/* ============================================================================
 * Styles, SubPaths, Elements & Layers
 * ============================================================================ */

void
spline_style_init_default (SplineStyle *st)
{
  memset (st, 0, sizeof (*st));
  st->opacity = 1.0;

  st->fill.kind = SPLINE_FILL_SOLID;
  st->fill.color = spline_color_from_hex ("#3584e4");

  st->fill.linear.angle = 0.0;
  st->fill.linear.stops = g_array_new (FALSE, FALSE, sizeof (SplineGradStop));
  SplineGradStop s0 = { 0.0, spline_color_from_hex ("#3584e4") };
  SplineGradStop s1 = { 1.0, spline_color_from_hex ("#9141ac") };
  g_array_append_val (st->fill.linear.stops, s0);
  g_array_append_val (st->fill.linear.stops, s1);

  st->fill.radial.cx = 0.5;
  st->fill.radial.cy = 0.5;
  st->fill.radial.r = 0.5;
  st->fill.radial.stops = g_array_new (FALSE, FALSE, sizeof (SplineGradStop));
  SplineGradStop rs0 = { 0.0, spline_color_from_hex ("#62a0ea") };
  SplineGradStop rs1 = { 1.0, spline_color_from_hex ("#1c71d8") };
  g_array_append_val (st->fill.radial.stops, rs0);
  g_array_append_val (st->fill.radial.stops, rs1);

  st->stroke.enabled = TRUE;
  st->stroke.color = spline_color_from_hex ("#1a5fb4");
  st->stroke.width = 2.0;
  st->stroke.opacity = 1.0;
  st->stroke.linecap = SPLINE_CAP_ROUND;
  st->stroke.linejoin = SPLINE_JOIN_ROUND;
  st->stroke.dash_preset = SPLINE_DASH_SOLID;
  st->stroke.marker_start = SPLINE_MARKER_NONE;
  st->stroke.marker_end = SPLINE_MARKER_NONE;
}

void
spline_style_copy (const SplineStyle *src, SplineStyle *dst)
{
  *dst = *src;
  dst->fill.linear.stops = g_array_new (FALSE, FALSE, sizeof (SplineGradStop));
  if (src->fill.linear.stops && src->fill.linear.stops->len > 0)
    g_array_append_vals (dst->fill.linear.stops,
                         src->fill.linear.stops->data,
                         src->fill.linear.stops->len);

  dst->fill.radial.stops = g_array_new (FALSE, FALSE, sizeof (SplineGradStop));
  if (src->fill.radial.stops && src->fill.radial.stops->len > 0)
    g_array_append_vals (dst->fill.radial.stops,
                         src->fill.radial.stops->data,
                         src->fill.radial.stops->len);
}

void
spline_style_clear (SplineStyle *st)
{
  if (!st) return;
  g_clear_pointer (&st->fill.linear.stops, g_array_unref);
  g_clear_pointer (&st->fill.radial.stops, g_array_unref);
}

SplineSubPath *
spline_subpath_new (gboolean closed)
{
  SplineSubPath *sp = g_new0 (SplineSubPath, 1);
  sp->nodes = g_array_new (FALSE, TRUE, sizeof (SplinePathNode));
  sp->closed = closed;
  return sp;
}

SplineSubPath *
spline_subpath_copy (const SplineSubPath *sp)
{
  SplineSubPath *cp = spline_subpath_new (sp->closed);
  if (sp->nodes && sp->nodes->len > 0)
    g_array_append_vals (cp->nodes, sp->nodes->data, sp->nodes->len);
  return cp;
}

void
spline_subpath_free (SplineSubPath *sp)
{
  if (!sp) return;
  g_clear_pointer (&sp->nodes, g_array_unref);
  g_free (sp);
}

SplineElement *
spline_element_new (SplineElementType type, const char *id)
{
  SplineElement *el = g_new0 (SplineElement, 1);
  el->type = type;
  el->id = g_strdup (id ? id : "");
  el->name = g_strdup (id ? id : "");
  el->visible = TRUE;
  el->locked = FALSE;
  spline_style_init_default (&el->style);
  el->extra_transform = spline_transform_identity ();

  switch (type) {
    case SPLINE_ELEM_RECT:
      el->data.rect.width = 100.0;
      el->data.rect.height = 80.0;
      break;
    case SPLINE_ELEM_ELLIPSE:
      el->data.ellipse.cx = 50.0;
      el->data.ellipse.cy = 50.0;
      el->data.ellipse.rx = 40.0;
      el->data.ellipse.ry = 40.0;
      break;
    case SPLINE_ELEM_LINE:
      el->data.line.x2 = 100.0;
      break;
    case SPLINE_ELEM_POLYGON:
      el->data.poly.cx = 50.0;
      el->data.poly.cy = 50.0;
      el->data.poly.rx = 40.0;
      el->data.poly.ry = 40.0;
      el->data.poly.sides = 5;
      el->data.poly.inner_ratio = 0.45;
      break;
    case SPLINE_ELEM_PATH:
      el->data.path.subpaths = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_subpath_free);
      break;
    case SPLINE_ELEM_TEXT:
      el->data.text.text = g_strdup ("Text");
      el->data.text.font_family = g_strdup ("Cantarell");
      el->data.text.font_size = 28.0;
      break;
    case SPLINE_ELEM_GROUP:
      el->data.group.children = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_element_free);
      break;
  }
  return el;
}

SplineElement *
spline_element_copy (const SplineElement *el)
{
  SplineElement *cp = g_new0 (SplineElement, 1);
  *cp = *el;
  cp->id = g_strdup (el->id);
  cp->name = g_strdup (el->name);
  spline_style_copy (&el->style, &cp->style);

  if (el->type == SPLINE_ELEM_PATH) {
    cp->data.path.subpaths = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_subpath_free);
    for (guint i = 0; i < el->data.path.subpaths->len; i++) {
      const SplineSubPath *sp = g_ptr_array_index (el->data.path.subpaths, i);
      g_ptr_array_add (cp->data.path.subpaths, spline_subpath_copy (sp));
    }
  } else if (el->type == SPLINE_ELEM_TEXT) {
    cp->data.text.text = g_strdup (el->data.text.text);
    cp->data.text.font_family = g_strdup (el->data.text.font_family);
  } else if (el->type == SPLINE_ELEM_GROUP) {
    cp->data.group.children = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_element_free);
    for (guint i = 0; i < el->data.group.children->len; i++) {
      const SplineElement *ch = g_ptr_array_index (el->data.group.children, i);
      g_ptr_array_add (cp->data.group.children, spline_element_copy (ch));
    }
  }
  return cp;
}

void
spline_element_free (SplineElement *el)
{
  if (!el) return;
  g_free (el->id);
  g_free (el->name);
  spline_style_clear (&el->style);
  if (el->type == SPLINE_ELEM_PATH) {
    g_clear_pointer (&el->data.path.subpaths, g_ptr_array_unref);
  } else if (el->type == SPLINE_ELEM_TEXT) {
    g_free (el->data.text.text);
    g_free (el->data.text.font_family);
  } else if (el->type == SPLINE_ELEM_GROUP) {
    g_clear_pointer (&el->data.group.children, g_ptr_array_unref);
  }
  g_free (el);
}

const char *
spline_element_type_label (const SplineElement *el)
{
  switch (el->type) {
    case SPLINE_ELEM_RECT:    return "Rectangle";
    case SPLINE_ELEM_ELLIPSE: return "Ellipse";
    case SPLINE_ELEM_LINE:    return "Line";
    case SPLINE_ELEM_POLYGON: return el->data.poly.is_star ? "Star" : "Polygon";
    case SPLINE_ELEM_PATH:    return "Path";
    case SPLINE_ELEM_TEXT:    return "Text";
    case SPLINE_ELEM_GROUP:   return "Group";
  }
  return "Element";
}

SplineLayer *
spline_layer_new (const char *id, const char *name)
{
  SplineLayer *lyr = g_new0 (SplineLayer, 1);
  lyr->id = g_strdup (id);
  lyr->name = g_strdup (name ? name : "Layer");
  lyr->visible = TRUE;
  lyr->locked = FALSE;
  lyr->children = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_element_free);
  return lyr;
}

SplineLayer *
spline_layer_copy (const SplineLayer *layer)
{
  SplineLayer *cp = spline_layer_new (layer->id, layer->name);
  cp->visible = layer->visible;
  cp->locked = layer->locked;
  for (guint i = 0; i < layer->children->len; i++) {
    const SplineElement *el = g_ptr_array_index (layer->children, i);
    g_ptr_array_add (cp->children, spline_element_copy (el));
  }
  return cp;
}

void
spline_layer_free (SplineLayer *layer)
{
  if (!layer) return;
  g_free (layer->id);
  g_free (layer->name);
  g_clear_pointer (&layer->children, g_ptr_array_unref);
  g_free (layer);
}

/* ============================================================================
 * Element Geometry & Hit Testing
 * ============================================================================ */

GArray *
spline_polygon_compute_vertices (const SplineElement *el)
{
  GArray *pts = g_array_new (FALSE, FALSE, sizeof (SplinePoint));
  if (el->type != SPLINE_ELEM_POLYGON)
    return pts;
  int n = MAX (3, el->data.poly.sides);
  double start_ang = -M_PI * 0.5;
  if (el->data.poly.is_star) {
    int total = n * 2;
    double ir = CLAMP (el->data.poly.inner_ratio, 0.1, 0.95);
    for (int i = 0; i < total; i++) {
      double ang = start_ang + (2.0 * M_PI * i) / total;
      double s = (i % 2 == 0) ? 1.0 : ir;
      SplinePoint p = {
        el->data.poly.cx + el->data.poly.rx * s * cos (ang),
        el->data.poly.cy + el->data.poly.ry * s * sin (ang),
      };
      g_array_append_val (pts, p);
    }
  } else {
    for (int i = 0; i < n; i++) {
      double ang = start_ang + (2.0 * M_PI * i) / n;
      SplinePoint p = {
        el->data.poly.cx + el->data.poly.rx * cos (ang),
        el->data.poly.cy + el->data.poly.ry * sin (ang),
      };
      g_array_append_val (pts, p);
    }
  }
  return pts;
}

void
spline_text_measure (const char *text,
                     const char *font_family,
                     double font_size,
                     gboolean bold,
                     gboolean italic,
                     double *out_w,
                     double *out_h)
{
  if (!text || !*text) {
    if (out_w) *out_w = MAX (8.0, font_size * 0.5);
    if (out_h) *out_h = MAX (10.0, font_size * 1.2);
    return;
  }
  cairo_surface_t *surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 1, 1);
  cairo_t *cr = cairo_create (surf);
  PangoLayout *layout = pango_cairo_create_layout (cr);
  PangoFontDescription *desc = pango_font_description_new ();
  pango_font_description_set_family (desc, (font_family && *font_family) ? font_family : "Cantarell");
  pango_font_description_set_absolute_size (desc, MAX (1.0, font_size) * PANGO_SCALE);
  pango_font_description_set_weight (desc, bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
  pango_font_description_set_style (desc, italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
  pango_layout_set_font_description (layout, desc);
  pango_layout_set_text (layout, text, -1);

  PangoRectangle logical;
  pango_layout_get_pixel_extents (layout, NULL, &logical);
  if (out_w) *out_w = MAX (4.0, (double) logical.width);
  if (out_h) *out_h = MAX (font_size * 1.1, (double) logical.height);

  pango_font_description_free (desc);
  g_object_unref (layout);
  cairo_destroy (cr);
  cairo_surface_destroy (surf);
}

SplineRect
spline_element_local_bbox (const SplineElement *el)
{
  switch (el->type) {
    case SPLINE_ELEM_RECT:
      return spline_rect_normalize ((SplineRect) {
          el->data.rect.x, el->data.rect.y, el->data.rect.width, el->data.rect.height });
    case SPLINE_ELEM_ELLIPSE:
      return (SplineRect) {
        el->data.ellipse.cx - fabs (el->data.ellipse.rx),
        el->data.ellipse.cy - fabs (el->data.ellipse.ry),
        fabs (el->data.ellipse.rx) * 2.0,
        fabs (el->data.ellipse.ry) * 2.0,
      };
    case SPLINE_ELEM_LINE: {
      double minx = MIN (el->data.line.x1, el->data.line.x2);
      double miny = MIN (el->data.line.y1, el->data.line.y2);
      return (SplineRect) {
        minx, miny,
        MAX (1.0, fabs (el->data.line.x2 - el->data.line.x1)),
        MAX (1.0, fabs (el->data.line.y2 - el->data.line.y1)),
      };
    }
    case SPLINE_ELEM_POLYGON: {
      g_autoptr (GArray) pts = spline_polygon_compute_vertices (el);
      if (pts->len == 0)
        return (SplineRect) { el->data.poly.cx, el->data.poly.cy, 0.0, 0.0 };
      SplinePoint p0 = g_array_index (pts, SplinePoint, 0);
      double minx = p0.x, maxx = p0.x, miny = p0.y, maxy = p0.y;
      for (guint i = 1; i < pts->len; i++) {
        SplinePoint p = g_array_index (pts, SplinePoint, i);
        minx = MIN (minx, p.x); maxx = MAX (maxx, p.x);
        miny = MIN (miny, p.y); maxy = MAX (maxy, p.y);
      }
      return (SplineRect) { minx, miny, MAX (1.0, maxx - minx), MAX (1.0, maxy - miny) };
    }
    case SPLINE_ELEM_PATH: {
      gboolean has_bb = FALSE;
      SplineRect bb = { 0 };
      for (guint s = 0; s < el->data.path.subpaths->len; s++) {
        const SplineSubPath *sp = g_ptr_array_index (el->data.path.subpaths, s);
        guint n = sp->nodes->len;
        if (n == 0) continue;
        if (n == 1) {
          SplinePathNode nd = g_array_index (sp->nodes, SplinePathNode, 0);
          SplineRect r = { nd.x, nd.y, 1.0, 1.0 };
          bb = has_bb ? spline_rect_union (bb, r) : r;
          has_bb = TRUE;
          continue;
        }
        guint segs = sp->closed ? n : (n - 1);
        for (guint i = 0; i < segs; i++) {
          SplinePathNode n0 = g_array_index (sp->nodes, SplinePathNode, i);
          SplinePathNode n1 = g_array_index (sp->nodes, SplinePathNode, (i + 1) % n);
          SplinePoint p0 = { n0.x, n0.y };
          SplinePoint p3 = { n1.x, n1.y };
          SplineRect r;
          if (!n0.has_out && !n1.has_in) {
            r = (SplineRect) {
              MIN (p0.x, p3.x), MIN (p0.y, p3.y),
              fabs (p3.x - p0.x), fabs (p3.y - p0.y),
            };
          } else {
            SplinePoint p1 = n0.has_out ? (SplinePoint) { n0.out_x, n0.out_y } : p0;
            SplinePoint p2 = n1.has_in ? (SplinePoint) { n1.in_x, n1.in_y } : p3;
            r = spline_cubic_bbox (p0, p1, p2, p3);
          }
          bb = has_bb ? spline_rect_union (bb, r) : r;
          has_bb = TRUE;
        }
      }
      if (!has_bb) return (SplineRect) { 0 };
      return (SplineRect) { bb.x, bb.y, MAX (1.0, bb.w), MAX (1.0, bb.h) };
    }
    case SPLINE_ELEM_TEXT: {
      double w = 0.0, h = 0.0;
      spline_text_measure (el->data.text.text, el->data.text.font_family,
                           el->data.text.font_size, el->data.text.bold,
                           el->data.text.italic, &w, &h);
      double top = el->data.text.y - el->data.text.font_size * 0.85;
      double left = el->data.text.x;
      if (el->data.text.align == SPLINE_TEXT_CENTER) left -= w * 0.5;
      else if (el->data.text.align == SPLINE_TEXT_RIGHT) left -= w;
      return (SplineRect) { left, top, w, h };
    }
    case SPLINE_ELEM_GROUP: {
      gboolean has_bb = FALSE;
      SplineRect bb = { 0 };
      for (guint i = 0; i < el->data.group.children->len; i++) {
        const SplineElement *ch = g_ptr_array_index (el->data.group.children, i);
        if (!ch->visible) continue;
        SplineRect cb = spline_element_world_bbox (ch, NULL);
        bb = has_bb ? spline_rect_union (bb, cb) : cb;
        has_bb = TRUE;
      }
      return has_bb ? bb : (SplineRect) { 0 };
    }
  }
  return (SplineRect) { 0 };
}

SplineTransform
spline_element_get_transform (const SplineElement *el)
{
  SplineTransform tf = el->has_extra_transform
                           ? el->extra_transform
                           : spline_transform_identity ();
  if (fabs (el->rotation) > 1e-9 || el->flip_x || el->flip_y) {
    SplineRect lb = spline_element_local_bbox (el);
    double cx = lb.x + lb.w * 0.5;
    double cy = lb.y + lb.h * 0.5;
    if (fabs (el->rotation) > 1e-9)
      tf = spline_transform_multiply (tf, spline_transform_rotate (el->rotation, cx, cy));
    if (el->flip_x || el->flip_y)
      tf = spline_transform_multiply (
          tf, spline_transform_scale (el->flip_x ? -1.0 : 1.0,
                                      el->flip_y ? -1.0 : 1.0,
                                      cx, cy));
  }
  return tf;
}

SplineRect
spline_element_world_bbox (const SplineElement *el, const SplineTransform *parent_tf)
{
  SplineTransform tf = spline_element_get_transform (el);
  if (parent_tf)
    tf = spline_transform_multiply (*parent_tf, tf);
  SplineRect lb = spline_element_local_bbox (el);
  return spline_transform_is_identity (tf) ? lb : spline_transform_apply_rect (tf, lb);
}

void
spline_element_translate (SplineElement *el, double dx, double dy)
{
  if (el->has_extra_transform && !spline_transform_is_identity (el->extra_transform)) {
    el->extra_transform = spline_transform_multiply (
        spline_transform_translate (dx, dy), el->extra_transform);
    return;
  }
  switch (el->type) {
    case SPLINE_ELEM_RECT:
      el->data.rect.x += dx;
      el->data.rect.y += dy;
      break;
    case SPLINE_ELEM_ELLIPSE:
      el->data.ellipse.cx += dx;
      el->data.ellipse.cy += dy;
      break;
    case SPLINE_ELEM_LINE:
      el->data.line.x1 += dx;
      el->data.line.y1 += dy;
      el->data.line.x2 += dx;
      el->data.line.y2 += dy;
      break;
    case SPLINE_ELEM_POLYGON:
      el->data.poly.cx += dx;
      el->data.poly.cy += dy;
      break;
    case SPLINE_ELEM_PATH:
      for (guint s = 0; s < el->data.path.subpaths->len; s++) {
        SplineSubPath *sp = g_ptr_array_index (el->data.path.subpaths, s);
        for (guint i = 0; i < sp->nodes->len; i++) {
          SplinePathNode *nd = &g_array_index (sp->nodes, SplinePathNode, i);
          nd->x += dx; nd->y += dy;
          if (nd->has_in) { nd->in_x += dx; nd->in_y += dy; }
          if (nd->has_out) { nd->out_x += dx; nd->out_y += dy; }
        }
      }
      break;
    case SPLINE_ELEM_TEXT:
      el->data.text.x += dx;
      el->data.text.y += dy;
      break;
    case SPLINE_ELEM_GROUP:
      for (guint i = 0; i < el->data.group.children->len; i++)
        spline_element_translate (g_ptr_array_index (el->data.group.children, i), dx, dy);
      break;
  }
}

void
spline_element_resize_to_bbox (SplineElement *el, SplineRect new_bbox)
{
  SplineRect b = spline_rect_normalize (new_bbox);
  switch (el->type) {
    case SPLINE_ELEM_RECT:
      el->data.rect.x = b.x;
      el->data.rect.y = b.y;
      el->data.rect.width = MAX (1.0, b.w);
      el->data.rect.height = MAX (1.0, b.h);
      break;
    case SPLINE_ELEM_ELLIPSE:
      el->data.ellipse.rx = MAX (0.5, b.w * 0.5);
      el->data.ellipse.ry = MAX (0.5, b.h * 0.5);
      el->data.ellipse.cx = b.x + el->data.ellipse.rx;
      el->data.ellipse.cy = b.y + el->data.ellipse.ry;
      break;
    case SPLINE_ELEM_LINE: {
      double ox = MIN (el->data.line.x1, el->data.line.x2);
      double oy = MIN (el->data.line.y1, el->data.line.y2);
      double ow = fabs (el->data.line.x2 - el->data.line.x1);
      double oh = fabs (el->data.line.y2 - el->data.line.y1);
      double sx = (ow > 1e-6) ? (b.w / ow) : 1.0;
      double sy = (oh > 1e-6) ? (b.h / oh) : 1.0;
      el->data.line.x1 = b.x + (el->data.line.x1 - ox) * sx;
      el->data.line.y1 = b.y + (el->data.line.y1 - oy) * sy;
      el->data.line.x2 = b.x + (el->data.line.x2 - ox) * sx;
      el->data.line.y2 = b.y + (el->data.line.y2 - oy) * sy;
      break;
    }
    case SPLINE_ELEM_POLYGON: {
      SplineRect old = spline_element_local_bbox (el);
      if (old.w > 1e-6) el->data.poly.rx *= b.w / old.w;
      if (old.h > 1e-6) el->data.poly.ry *= b.h / old.h;
      SplineRect cur = spline_element_local_bbox (el);
      el->data.poly.cx += b.x - cur.x;
      el->data.poly.cy += b.y - cur.y;
      break;
    }
    case SPLINE_ELEM_PATH: {
      SplineRect old = spline_element_local_bbox (el);
      double sx = (old.w > 1e-6) ? (b.w / old.w) : 1.0;
      double sy = (old.h > 1e-6) ? (b.h / old.h) : 1.0;
      for (guint s = 0; s < el->data.path.subpaths->len; s++) {
        SplineSubPath *sp = g_ptr_array_index (el->data.path.subpaths, s);
        for (guint i = 0; i < sp->nodes->len; i++) {
          SplinePathNode *nd = &g_array_index (sp->nodes, SplinePathNode, i);
          nd->x = b.x + (nd->x - old.x) * sx;
          nd->y = b.y + (nd->y - old.y) * sy;
          if (nd->has_in) {
            nd->in_x = b.x + (nd->in_x - old.x) * sx;
            nd->in_y = b.y + (nd->in_y - old.y) * sy;
          }
          if (nd->has_out) {
            nd->out_x = b.x + (nd->out_x - old.x) * sx;
            nd->out_y = b.y + (nd->out_y - old.y) * sy;
          }
        }
      }
      break;
    }
    case SPLINE_ELEM_TEXT: {
      SplineRect old = spline_element_local_bbox (el);
      if (old.h > 1e-6)
        el->data.text.font_size = MAX (6.0, el->data.text.font_size * (b.h / old.h));
      SplineRect cur = spline_element_local_bbox (el);
      el->data.text.x += b.x - cur.x;
      el->data.text.y += b.y - cur.y;
      break;
    }
    case SPLINE_ELEM_GROUP: {
      SplineRect old = spline_element_local_bbox (el);
      if (old.w < 1e-6 || old.h < 1e-6) break;
      double sx = b.w / old.w, sy = b.h / old.h;
      for (guint i = 0; i < el->data.group.children->len; i++) {
        SplineElement *ch = g_ptr_array_index (el->data.group.children, i);
        SplineRect cb = spline_element_world_bbox (ch, NULL);
        SplineRect nb = {
          b.x + (cb.x - old.x) * sx,
          b.y + (cb.y - old.y) * sy,
          MAX (1.0, cb.w * sx),
          MAX (1.0, cb.h * sy),
        };
        spline_element_resize_to_bbox (ch, nb);
      }
      break;
    }
  }
}

static gboolean
point_in_poly (double x, double y, const SplinePoint *pts, guint n)
{
  if (n < 3) return FALSE;
  gboolean inside = FALSE;
  guint j = n - 1;
  for (guint i = 0; i < n; i++) {
    double xi = pts[i].x, yi = pts[i].y;
    double xj = pts[j].x, yj = pts[j].y;
    if (((yi > y) != (yj > y)) &&
        (x < (xj - xi) * (y - yi) / (fabs (yj - yi) > 1e-12 ? (yj - yi) : 1e-12) + xi)) {
      inside = !inside;
    }
    j = i;
  }
  return inside;
}

static GArray *
flatten_subpath (const SplineSubPath *sp, int steps)
{
  GArray *pts = g_array_new (FALSE, FALSE, sizeof (SplinePoint));
  guint n = sp->nodes->len;
  if (n == 0) return pts;
  SplinePathNode first = g_array_index (sp->nodes, SplinePathNode, 0);
  SplinePoint fp = { first.x, first.y };
  g_array_append_val (pts, fp);
  guint segs = sp->closed ? n : (n - 1);
  for (guint i = 0; i < segs; i++) {
    SplinePathNode n0 = g_array_index (sp->nodes, SplinePathNode, i);
    SplinePathNode n1 = g_array_index (sp->nodes, SplinePathNode, (i + 1) % n);
    SplinePoint p0 = { n0.x, n0.y };
    SplinePoint p3 = { n1.x, n1.y };
    if (!n0.has_out && !n1.has_in) {
      g_array_append_val (pts, p3);
    } else {
      SplinePoint p1 = n0.has_out ? (SplinePoint) { n0.out_x, n0.out_y } : p0;
      SplinePoint p2 = n1.has_in ? (SplinePoint) { n1.in_x, n1.in_y } : p3;
      for (int s = 1; s <= steps; s++) {
        SplinePoint pt = spline_eval_cubic (p0, p1, p2, p3, (double) s / steps);
        g_array_append_val (pts, pt);
      }
    }
  }
  return pts;
}

gboolean
spline_element_hit_test (const SplineElement *el,
                         double x,
                         double y,
                         double tol,
                         const SplineTransform *parent_tf)
{
  if (!el->visible)
    return FALSE;
  SplineTransform tf = spline_element_get_transform (el);
  if (parent_tf)
    tf = spline_transform_multiply (*parent_tf, tf);
  double lx = x, ly = y;
  if (!spline_transform_is_identity (tf))
    spline_transform_apply (spline_transform_invert (tf), x, y, &lx, &ly);

  double stroke_pad = el->style.stroke.enabled ? el->style.stroke.width * 0.5 : 0.0;
  double pad = tol + stroke_pad;
  gboolean has_fill = el->style.fill.kind != SPLINE_FILL_NONE;

  switch (el->type) {
    case SPLINE_ELEM_RECT: {
      SplineRect b = spline_element_local_bbox (el);
      if (has_fill) return spline_rect_contains (b, lx, ly, pad);
      gboolean outer = spline_rect_contains (b, lx, ly, pad);
      gboolean inner = (b.w > 2 * pad && b.h > 2 * pad)
                           ? spline_rect_contains (b, lx, ly, -pad)
                           : FALSE;
      return outer && !inner;
    }
    case SPLINE_ELEM_ELLIPSE: {
      double rx = MAX (1.0, fabs (el->data.ellipse.rx));
      double ry = MAX (1.0, fabs (el->data.ellipse.ry));
      double dx = lx - el->data.ellipse.cx;
      double dy = ly - el->data.ellipse.cy;
      double nx = dx / (rx + pad), ny = dy / (ry + pad);
      if (nx * nx + ny * ny > 1.0) return FALSE;
      if (has_fill || rx <= pad || ry <= pad) return TRUE;
      double inx = dx / MAX (0.1, rx - pad);
      double iny = dy / MAX (0.1, ry - pad);
      return (inx * inx + iny * iny >= 1.0);
    }
    case SPLINE_ELEM_LINE:
      return spline_dist_point_segment ((SplinePoint) { lx, ly },
                                        (SplinePoint) { el->data.line.x1, el->data.line.y1 },
                                        (SplinePoint) { el->data.line.x2, el->data.line.y2 }) <= pad;
    case SPLINE_ELEM_POLYGON: {
      g_autoptr (GArray) pts = spline_polygon_compute_vertices (el);
      const SplinePoint *arr = (const SplinePoint *) pts->data;
      if (has_fill && point_in_poly (lx, ly, arr, pts->len))
        return TRUE;
      SplinePoint p = { lx, ly };
      for (guint i = 0; i < pts->len; i++) {
        if (spline_dist_point_segment (p, arr[i], arr[(i + 1) % pts->len]) <= pad)
          return TRUE;
      }
      return FALSE;
    }
    case SPLINE_ELEM_PATH: {
      SplinePoint p = { lx, ly };
      for (guint s = 0; s < el->data.path.subpaths->len; s++) {
        const SplineSubPath *sp = g_ptr_array_index (el->data.path.subpaths, s);
        guint n = sp->nodes->len;
        if (n == 0) continue;
        if (has_fill && sp->closed && n >= 3) {
          g_autoptr (GArray) poly = flatten_subpath (sp, 12);
          if (point_in_poly (lx, ly, (const SplinePoint *) poly->data, poly->len))
            return TRUE;
        }
        guint segs = sp->closed ? n : (n - 1);
        for (guint i = 0; i < segs; i++) {
          SplinePathNode n0 = g_array_index (sp->nodes, SplinePathNode, i);
          SplinePathNode n1 = g_array_index (sp->nodes, SplinePathNode, (i + 1) % n);
          SplinePoint p0 = { n0.x, n0.y }, p3 = { n1.x, n1.y };
          if (!n0.has_out && !n1.has_in) {
            if (spline_dist_point_segment (p, p0, p3) <= pad) return TRUE;
          } else {
            SplinePoint p1 = n0.has_out ? (SplinePoint) { n0.out_x, n0.out_y } : p0;
            SplinePoint p2 = n1.has_in ? (SplinePoint) { n1.in_x, n1.in_y } : p3;
            if (spline_dist_point_cubic (p, p0, p1, p2, p3, 16, NULL) <= pad) return TRUE;
          }
        }
      }
      return FALSE;
    }
    case SPLINE_ELEM_TEXT:
      return spline_rect_contains (spline_element_local_bbox (el), lx, ly, tol);
    case SPLINE_ELEM_GROUP:
      for (int i = (int) el->data.group.children->len - 1; i >= 0; i--) {
        const SplineElement *ch = g_ptr_array_index (el->data.group.children, (guint) i);
        if (ch->visible && spline_element_hit_test (ch, lx, ly, tol, NULL))
          return TRUE;
      }
      return FALSE;
  }
  return FALSE;
}

SplineElement *
spline_element_to_path (const SplineElement *el)
{
  if (el->type == SPLINE_ELEM_PATH || el->type == SPLINE_ELEM_TEXT || el->type == SPLINE_ELEM_GROUP)
    return NULL;

  SplineElement *p = spline_element_new (SPLINE_ELEM_PATH, el->id);
  g_free (p->name);
  p->name = g_strdup (el->name);
  p->visible = el->visible;
  p->locked = el->locked;
  spline_style_clear (&p->style);
  spline_style_copy (&el->style, &p->style);
  p->rotation = el->rotation;
  p->flip_x = el->flip_x;
  p->flip_y = el->flip_y;
  p->has_extra_transform = el->has_extra_transform;
  p->extra_transform = el->extra_transform;

  SplineSubPath *sp = spline_subpath_new (el->type != SPLINE_ELEM_LINE);
  if (el->type == SPLINE_ELEM_RECT) {
    SplineRect b = spline_element_local_bbox (el);
    double rx = MIN (el->data.rect.rx, b.w * 0.5);
    double ry = MIN (el->data.rect.ry > 0 ? el->data.rect.ry : rx, b.h * 0.5);
    if (rx <= 0.1 && ry <= 0.1) {
      SplinePathNode pts[4] = {
        { .x = b.x, .y = b.y },
        { .x = b.x + b.w, .y = b.y },
        { .x = b.x + b.w, .y = b.y + b.h },
        { .x = b.x, .y = b.y + b.h },
      };
      g_array_append_vals (sp->nodes, pts, 4);
    } else {
      double k = 0.5522847498;
      double kx = rx * k, ky = ry * k;
      SplinePathNode pts[8] = {
        { .x = b.x + rx, .y = b.y, .has_in = TRUE, .in_x = b.x + rx - kx, .in_y = b.y },
        { .x = b.x + b.w - rx, .y = b.y, .has_out = TRUE, .out_x = b.x + b.w - rx + kx, .out_y = b.y },
        { .x = b.x + b.w, .y = b.y + ry, .has_in = TRUE, .in_x = b.x + b.w, .in_y = b.y + ry - ky },
        { .x = b.x + b.w, .y = b.y + b.h - ry, .has_out = TRUE, .out_x = b.x + b.w, .out_y = b.y + b.h - ry + ky },
        { .x = b.x + b.w - rx, .y = b.y + b.h, .has_in = TRUE, .in_x = b.x + b.w - rx + kx, .in_y = b.y + b.h },
        { .x = b.x + rx, .y = b.y + b.h, .has_out = TRUE, .out_x = b.x + rx - kx, .out_y = b.y + b.h },
        { .x = b.x, .y = b.y + b.h - ry, .has_in = TRUE, .in_x = b.x, .in_y = b.y + b.h - ry + ky },
        { .x = b.x, .y = b.y + ry, .has_out = TRUE, .out_x = b.x, .out_y = b.y + ry - ky },
      };
      g_array_append_vals (sp->nodes, pts, 8);
    }
  } else if (el->type == SPLINE_ELEM_ELLIPSE) {
    double k = 0.5522847498;
    double cx = el->data.ellipse.cx, cy = el->data.ellipse.cy;
    double rx = el->data.ellipse.rx, ry = el->data.ellipse.ry;
    double kx = rx * k, ky = ry * k;
    SplinePathNode pts[4] = {
      { cx, cy - ry, TRUE, cx - kx, cy - ry, TRUE, cx + kx, cy - ry, TRUE },
      { cx + rx, cy, TRUE, cx + rx, cy - ky, TRUE, cx + rx, cy + ky, TRUE },
      { cx, cy + ry, TRUE, cx + kx, cy + ry, TRUE, cx - kx, cy + ry, TRUE },
      { cx - rx, cy, TRUE, cx - rx, cy + ky, TRUE, cx - rx, cy - ky, TRUE },
    };
    g_array_append_vals (sp->nodes, pts, 4);
  } else if (el->type == SPLINE_ELEM_LINE) {
    SplinePathNode pts[2] = {
      { .x = el->data.line.x1, .y = el->data.line.y1 },
      { .x = el->data.line.x2, .y = el->data.line.y2 },
    };
    g_array_append_vals (sp->nodes, pts, 2);
  } else if (el->type == SPLINE_ELEM_POLYGON) {
    g_autoptr (GArray) v = spline_polygon_compute_vertices (el);
    for (guint i = 0; i < v->len; i++) {
      SplinePoint pt = g_array_index (v, SplinePoint, i);
      SplinePathNode nd = { .x = pt.x, .y = pt.y };
      g_array_append_val (sp->nodes, nd);
    }
  }
  g_ptr_array_add (p->data.path.subpaths, sp);
  return p;
}

/* ============================================================================
 * Document Lifecycle & Operations
 * ============================================================================ */

SplineDocument *
spline_document_new (double width, double height, const char *background)
{
  SplineDocument *doc = g_new0 (SplineDocument, 1);
  doc->width = width > 0 ? width : 800.0;
  doc->height = height > 0 ? height : 600.0;
  doc->background = g_strdup (background ? background : "transparent");
  doc->layers = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_layer_free);
  g_ptr_array_add (doc->layers, spline_layer_new ("layer-1", "Layer 1"));
  doc->active_layer_id = g_strdup ("layer-1");
  doc->grid_size = 20.0;
  doc->show_grid = FALSE;
  doc->snap_to_grid = FALSE;
  doc->snap_to_objects = TRUE;
  spline_style_init_default (&doc->default_style);
  doc->id_counter = 1;
  doc->undo_stack = g_ptr_array_new_with_free_func (history_snapshot_free);
  doc->redo_stack = g_ptr_array_new_with_free_func (history_snapshot_free);
  return doc;
}

void
spline_document_free (SplineDocument *doc)
{
  if (!doc) return;
  g_free (doc->background);
  g_clear_pointer (&doc->layers, g_ptr_array_unref);
  g_free (doc->active_layer_id);
  g_clear_object (&doc->file);
  spline_style_clear (&doc->default_style);
  g_clear_pointer (&doc->undo_stack, g_ptr_array_unref);
  g_clear_pointer (&doc->redo_stack, g_ptr_array_unref);
  g_free (doc);
}

double spline_document_get_width (const SplineDocument *doc) { return doc ? doc->width : 0.0; }
double spline_document_get_height (const SplineDocument *doc) { return doc ? doc->height : 0.0; }
const char *spline_document_get_background (const SplineDocument *doc) { return doc ? doc->background : "transparent"; }
GFile *spline_document_get_file (const SplineDocument *doc) { return doc ? doc->file : NULL; }

void
spline_document_set_file (SplineDocument *doc, GFile *file)
{
  if (!doc) return;
  g_set_object (&doc->file, file);
}

gboolean spline_document_get_modified (const SplineDocument *doc) { return doc ? doc->modified : FALSE; }
void spline_document_set_modified (SplineDocument *doc, gboolean mod) { if (doc) doc->modified = mod; }

static void
collect_ids_in_elements (const GPtrArray *elems, GHashTable *set)
{
  for (guint i = 0; i < elems->len; i++) {
    const SplineElement *el = g_ptr_array_index (elems, i);
    g_hash_table_add (set, el->id);
    if (el->type == SPLINE_ELEM_GROUP)
      collect_ids_in_elements (el->data.group.children, set);
  }
}

static GHashTable *
document_all_ids (const SplineDocument *doc)
{
  GHashTable *set = g_hash_table_new (g_str_hash, g_str_equal);
  for (guint i = 0; i < doc->layers->len; i++) {
    const SplineLayer *l = g_ptr_array_index (doc->layers, i);
    g_hash_table_add (set, l->id);
    collect_ids_in_elements (l->children, set);
  }
  return set;
}

char *
spline_document_next_id (SplineDocument *doc, const char *prefix)
{
  g_autoptr (GHashTable) existing = document_all_ids (doc);
  const char *pfx = (prefix && *prefix) ? prefix : "obj";
  while (TRUE) {
    doc->id_counter++;
    char *cand = g_strdup_printf ("%s-%d", pfx, doc->id_counter);
    if (!g_hash_table_contains (existing, cand))
      return cand;
    g_free (cand);
  }
}

SplineLayer *
spline_document_get_active_layer (SplineDocument *doc)
{
  for (guint i = 0; i < doc->layers->len; i++) {
    SplineLayer *l = g_ptr_array_index (doc->layers, i);
    if (g_strcmp0 (l->id, doc->active_layer_id) == 0)
      return l;
  }
  if (doc->layers->len == 0)
    g_ptr_array_add (doc->layers, spline_layer_new ("layer-1", "Layer 1"));
  SplineLayer *first = g_ptr_array_index (doc->layers, 0);
  g_free (doc->active_layer_id);
  doc->active_layer_id = g_strdup (first->id);
  return first;
}

SplineLayer *
spline_document_add_layer (SplineDocument *doc, const char *name)
{
  g_autofree char *lid = spline_document_next_id (doc, "layer");
  g_autofree char *lname = name ? g_strdup (name) : g_strdup_printf ("Layer %u", doc->layers->len + 1);
  SplineLayer *lyr = spline_layer_new (lid, lname);
  g_ptr_array_add (doc->layers, lyr);
  g_free (doc->active_layer_id);
  doc->active_layer_id = g_strdup (lid);
  doc->modified = TRUE;
  return lyr;
}

gboolean
spline_document_remove_layer (SplineDocument *doc, const char *layer_id)
{
  if (doc->layers->len <= 1)
    return FALSE;
  for (guint i = 0; i < doc->layers->len; i++) {
    SplineLayer *l = g_ptr_array_index (doc->layers, i);
    if (g_strcmp0 (l->id, layer_id) == 0) {
      g_ptr_array_remove_index (doc->layers, i);
      if (g_strcmp0 (doc->active_layer_id, layer_id) == 0) {
        SplineLayer *fallback = g_ptr_array_index (doc->layers, i > 0 ? i - 1 : 0);
        g_free (doc->active_layer_id);
        doc->active_layer_id = g_strdup (fallback->id);
      }
      doc->modified = TRUE;
      return TRUE;
    }
  }
  return FALSE;
}

SplineElement *
spline_document_add_element (SplineDocument *doc, SplineElement *el, const char *layer_id)
{
  SplineLayer *target = NULL;
  if (layer_id) {
    for (guint i = 0; i < doc->layers->len; i++) {
      SplineLayer *l = g_ptr_array_index (doc->layers, i);
      if (g_strcmp0 (l->id, layer_id) == 0) { target = l; break; }
    }
  }
  if (!target)
    target = spline_document_get_active_layer (doc);

  g_autoptr (GHashTable) existing = document_all_ids (doc);
  if (!el->id || !*el->id || g_hash_table_contains (existing, el->id)) {
    g_free (el->id);
    g_autofree char *pfx = g_ascii_strdown (spline_element_type_label (el), -1);
    el->id = spline_document_next_id (doc, pfx);
  }
  if (!el->name || !*el->name || g_strcmp0 (el->name, el->id) == 0) {
    g_free (el->name);
    el->name = g_strdup_printf ("%s %d", spline_element_type_label (el), doc->id_counter);
  }
  g_ptr_array_add (target->children, el);
  doc->modified = TRUE;
  return el;
}

static SplineElement *
find_in_array (const GPtrArray *arr, const char *id)
{
  for (guint i = 0; i < arr->len; i++) {
    SplineElement *el = g_ptr_array_index (arr, i);
    if (g_strcmp0 (el->id, id) == 0)
      return el;
    if (el->type == SPLINE_ELEM_GROUP) {
      SplineElement *found = find_in_array (el->data.group.children, id);
      if (found) return found;
    }
  }
  return NULL;
}

SplineElement *
spline_document_find_element (const SplineDocument *doc, const char *id)
{
  if (!doc || !id) return NULL;
  for (guint i = 0; i < doc->layers->len; i++) {
    const SplineLayer *l = g_ptr_array_index (doc->layers, i);
    SplineElement *found = find_in_array (l->children, id);
    if (found) return found;
  }
  return NULL;
}

SplineLayer *
spline_document_find_layer_of (const SplineDocument *doc, const char *elem_id)
{
  if (!doc || !elem_id) return NULL;
  for (guint i = 0; i < doc->layers->len; i++) {
    SplineLayer *l = g_ptr_array_index (doc->layers, i);
    if (find_in_array (l->children, elem_id))
      return l;
  }
  return NULL;
}

static int
prune_elements (GPtrArray *arr, GHashTable *ids)
{
  int removed = 0;
  for (int i = (int) arr->len - 1; i >= 0; i--) {
    SplineElement *el = g_ptr_array_index (arr, (guint) i);
    if (g_hash_table_contains (ids, el->id)) {
      g_ptr_array_remove_index (arr, (guint) i);
      removed++;
    } else if (el->type == SPLINE_ELEM_GROUP) {
      removed += prune_elements (el->data.group.children, ids);
    }
  }
  return removed;
}

int
spline_document_remove_elements (SplineDocument *doc, GHashTable *ids)
{
  if (!ids || g_hash_table_size (ids) == 0)
    return 0;
  int removed = 0;
  for (guint i = 0; i < doc->layers->len; i++) {
    SplineLayer *l = g_ptr_array_index (doc->layers, i);
    removed += prune_elements (l->children, ids);
  }
  if (removed > 0)
    doc->modified = TRUE;
  return removed;
}

SplineElement *
spline_document_hit_test (const SplineDocument *doc, double x, double y, double tol)
{
  for (int li = (int) doc->layers->len - 1; li >= 0; li--) {
    const SplineLayer *l = g_ptr_array_index (doc->layers, (guint) li);
    if (!l->visible || l->locked) continue;
    for (int ei = (int) l->children->len - 1; ei >= 0; ei--) {
      SplineElement *el = g_ptr_array_index (l->children, (guint) ei);
      if (el->visible && !el->locked && spline_element_hit_test (el, x, y, tol, NULL))
        return el;
    }
  }
  return NULL;
}

GPtrArray *
spline_document_elements_in_rect (const SplineDocument *doc, SplineRect rect)
{
  SplineRect r = spline_rect_normalize (rect);
  GPtrArray *hits = g_ptr_array_new ();
  for (guint li = 0; li < doc->layers->len; li++) {
    const SplineLayer *l = g_ptr_array_index (doc->layers, li);
    if (!l->visible || l->locked) continue;
    for (guint ei = 0; ei < l->children->len; ei++) {
      SplineElement *el = g_ptr_array_index (l->children, ei);
      if (el->visible && !el->locked &&
          spline_rect_intersects (spline_element_world_bbox (el, NULL), r)) {
        g_ptr_array_add (hits, el);
      }
    }
  }
  return hits;
}

gboolean
spline_document_z_order (SplineDocument *doc, GHashTable *ids, const char *action)
{
  if (!ids || g_hash_table_size (ids) == 0)
    return FALSE;
  gboolean changed = FALSE;
  for (guint li = 0; li < doc->layers->len; li++) {
    SplineLayer *l = g_ptr_array_index (doc->layers, li);
    GPtrArray *ch = l->children;
    if (ch->len < 2) continue;

    if (g_strcmp0 (action, "front") == 0) {
      g_autoptr (GPtrArray) stay = g_ptr_array_new ();
      g_autoptr (GPtrArray) move = g_ptr_array_new ();
      for (guint i = 0; i < ch->len; i++) {
        SplineElement *el = g_ptr_array_index (ch, i);
        g_ptr_array_add (g_hash_table_contains (ids, el->id) ? move : stay, el);
      }
      if (move->len > 0 && stay->len > 0) {
        for (guint i = 0; i < stay->len; i++) ch->pdata[i] = stay->pdata[i];
        for (guint i = 0; i < move->len; i++) ch->pdata[stay->len + i] = move->pdata[i];
        changed = TRUE;
      }
    } else if (g_strcmp0 (action, "back") == 0) {
      g_autoptr (GPtrArray) stay = g_ptr_array_new ();
      g_autoptr (GPtrArray) move = g_ptr_array_new ();
      for (guint i = 0; i < ch->len; i++) {
        SplineElement *el = g_ptr_array_index (ch, i);
        g_ptr_array_add (g_hash_table_contains (ids, el->id) ? move : stay, el);
      }
      if (move->len > 0 && stay->len > 0) {
        for (guint i = 0; i < move->len; i++) ch->pdata[i] = move->pdata[i];
        for (guint i = 0; i < stay->len; i++) ch->pdata[move->len + i] = stay->pdata[i];
        changed = TRUE;
      }
    } else if (g_strcmp0 (action, "up") == 0) {
      for (int i = (int) ch->len - 2; i >= 0; i--) {
        SplineElement *a = g_ptr_array_index (ch, (guint) i);
        SplineElement *b = g_ptr_array_index (ch, (guint) i + 1);
        if (g_hash_table_contains (ids, a->id) && !g_hash_table_contains (ids, b->id)) {
          ch->pdata[i] = b;
          ch->pdata[i + 1] = a;
          changed = TRUE;
        }
      }
    } else if (g_strcmp0 (action, "down") == 0) {
      for (guint i = 1; i < ch->len; i++) {
        SplineElement *prev = g_ptr_array_index (ch, i - 1);
        SplineElement *cur = g_ptr_array_index (ch, i);
        if (g_hash_table_contains (ids, cur->id) && !g_hash_table_contains (ids, prev->id)) {
          ch->pdata[i - 1] = cur;
          ch->pdata[i] = prev;
          changed = TRUE;
        }
      }
    }
  }
  if (changed) doc->modified = TRUE;
  return changed;
}

gboolean
spline_document_align (SplineDocument *doc, GHashTable *ids, const char *mode)
{
  g_autoptr (GPtrArray) elems = g_ptr_array_new ();
  GHashTableIter iter;
  gpointer key;
  g_hash_table_iter_init (&iter, ids);
  while (g_hash_table_iter_next (&iter, &key, NULL)) {
    SplineElement *el = spline_document_find_element (doc, (const char *) key);
    if (el) g_ptr_array_add (elems, el);
  }
  if (elems->len == 0) return FALSE;

  SplineRect ref;
  if (elems->len == 1) {
    ref = (SplineRect) { 0.0, 0.0, doc->width, doc->height };
  } else {
    ref = spline_element_world_bbox (g_ptr_array_index (elems, 0), NULL);
    for (guint i = 1; i < elems->len; i++)
      ref = spline_rect_union (ref, spline_element_world_bbox (g_ptr_array_index (elems, i), NULL));
  }

  gboolean changed = FALSE;
  for (guint i = 0; i < elems->len; i++) {
    SplineElement *el = g_ptr_array_index (elems, i);
    SplineRect b = spline_element_world_bbox (el, NULL);
    double dx = 0.0, dy = 0.0;
    if (g_strcmp0 (mode, "left") == 0) dx = ref.x - b.x;
    else if (g_strcmp0 (mode, "center_h") == 0) dx = (ref.x + ref.w * 0.5) - (b.x + b.w * 0.5);
    else if (g_strcmp0 (mode, "right") == 0) dx = (ref.x + ref.w) - (b.x + b.w);
    else if (g_strcmp0 (mode, "top") == 0) dy = ref.y - b.y;
    else if (g_strcmp0 (mode, "center_v") == 0) dy = (ref.y + ref.h * 0.5) - (b.y + b.h * 0.5);
    else if (g_strcmp0 (mode, "bottom") == 0) dy = (ref.y + ref.h) - (b.y + b.h);
    if (fabs (dx) > 1e-6 || fabs (dy) > 1e-6) {
      spline_element_translate (el, dx, dy);
      changed = TRUE;
    }
  }
  if (changed) doc->modified = TRUE;
  return changed;
}

static gint
cmp_elem_cx (gconstpointer a, gconstpointer b)
{
  const SplineElement *ea = *(const SplineElement **) a;
  const SplineElement *eb = *(const SplineElement **) b;
  SplineRect ba = spline_element_world_bbox (ea, NULL);
  SplineRect bb = spline_element_world_bbox (eb, NULL);
  double ca = ba.x + ba.w * 0.5, cb = bb.x + bb.w * 0.5;
  return (ca < cb) ? -1 : ((ca > cb) ? 1 : 0);
}

static gint
cmp_elem_cy (gconstpointer a, gconstpointer b)
{
  const SplineElement *ea = *(const SplineElement **) a;
  const SplineElement *eb = *(const SplineElement **) b;
  SplineRect ba = spline_element_world_bbox (ea, NULL);
  SplineRect bb = spline_element_world_bbox (eb, NULL);
  double ca = ba.y + ba.h * 0.5, cb = bb.y + bb.h * 0.5;
  return (ca < cb) ? -1 : ((ca > cb) ? 1 : 0);
}

gboolean
spline_document_distribute (SplineDocument *doc, GHashTable *ids, char axis)
{
  g_autoptr (GPtrArray) elems = g_ptr_array_new ();
  GHashTableIter iter;
  gpointer key;
  g_hash_table_iter_init (&iter, ids);
  while (g_hash_table_iter_next (&iter, &key, NULL)) {
    SplineElement *el = spline_document_find_element (doc, (const char *) key);
    if (el) g_ptr_array_add (elems, el);
  }
  if (elems->len < 3) return FALSE;

  if (axis == 'h') {
    g_ptr_array_sort (elems, cmp_elem_cx);
    double total_w = 0.0;
    for (guint i = 0; i < elems->len; i++)
      total_w += spline_element_world_bbox (g_ptr_array_index (elems, i), NULL).w;
    SplineRect first = spline_element_world_bbox (g_ptr_array_index (elems, 0), NULL);
    SplineRect last = spline_element_world_bbox (g_ptr_array_index (elems, elems->len - 1), NULL);
    double gap = ((last.x + last.w) - first.x - total_w) / (double) (elems->len - 1);
    double cursor = first.x;
    for (guint i = 0; i < elems->len; i++) {
      SplineElement *el = g_ptr_array_index (elems, i);
      SplineRect b = spline_element_world_bbox (el, NULL);
      spline_element_translate (el, cursor - b.x, 0.0);
      cursor += b.w + gap;
    }
  } else {
    g_ptr_array_sort (elems, cmp_elem_cy);
    double total_h = 0.0;
    for (guint i = 0; i < elems->len; i++)
      total_h += spline_element_world_bbox (g_ptr_array_index (elems, i), NULL).h;
    SplineRect first = spline_element_world_bbox (g_ptr_array_index (elems, 0), NULL);
    SplineRect last = spline_element_world_bbox (g_ptr_array_index (elems, elems->len - 1), NULL);
    double gap = ((last.y + last.h) - first.y - total_h) / (double) (elems->len - 1);
    double cursor = first.y;
    for (guint i = 0; i < elems->len; i++) {
      SplineElement *el = g_ptr_array_index (elems, i);
      SplineRect b = spline_element_world_bbox (el, NULL);
      spline_element_translate (el, 0.0, cursor - b.y);
      cursor += b.h + gap;
    }
  }
  doc->modified = TRUE;
  return TRUE;
}

SplineElement *
spline_document_group (SplineDocument *doc, GHashTable *ids)
{
  if (!ids || g_hash_table_size (ids) < 2)
    return NULL;
  for (guint li = 0; li < doc->layers->len; li++) {
    SplineLayer *l = g_ptr_array_index (doc->layers, li);
    int first_idx = -1;
    int match_count = 0;
    for (guint i = 0; i < l->children->len; i++) {
      SplineElement *el = g_ptr_array_index (l->children, i);
      if (g_hash_table_contains (ids, el->id)) {
        if (first_idx < 0) first_idx = (int) i;
        match_count++;
      }
    }
    if (match_count >= 2) {
      g_autofree char *gid = spline_document_next_id (doc, "group");
      SplineElement *grp = spline_element_new (SPLINE_ELEM_GROUP, gid);
      g_free (grp->name);
      grp->name = g_strdup_printf ("Group %d", doc->id_counter);

      GPtrArray *kept = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_element_free);
      gboolean inserted = FALSE;
      for (guint i = 0; i < l->children->len; i++) {
        SplineElement *el = g_ptr_array_index (l->children, i);
        if (g_hash_table_contains (ids, el->id)) {
          if (!inserted) {
            g_ptr_array_add (kept, grp);
            inserted = TRUE;
          }
          g_ptr_array_add (grp->data.group.children, spline_element_copy (el));
        } else {
          g_ptr_array_add (kept, spline_element_copy (el));
        }
      }
      g_ptr_array_unref (l->children);
      l->children = kept;
      doc->modified = TRUE;
      return grp;
    }
  }
  return NULL;
}

GPtrArray *
spline_document_ungroup (SplineDocument *doc, const char *group_id)
{
  GPtrArray *released = g_ptr_array_new_with_free_func (g_free);
  for (guint li = 0; li < doc->layers->len; li++) {
    SplineLayer *l = g_ptr_array_index (doc->layers, li);
    for (guint i = 0; i < l->children->len; i++) {
      SplineElement *el = g_ptr_array_index (l->children, i);
      if (el->type == SPLINE_ELEM_GROUP && g_strcmp0 (el->id, group_id) == 0) {
        SplineTransform tf = spline_element_get_transform (el);
        gboolean has_tf = !spline_transform_is_identity (tf);
        GPtrArray *new_list = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_element_free);
        for (guint j = 0; j < l->children->len; j++) {
          if (j == i) {
            for (guint k = 0; k < el->data.group.children->len; k++) {
              SplineElement *ch = spline_element_copy (g_ptr_array_index (el->data.group.children, k));
              if (has_tf) {
                ch->extra_transform = ch->has_extra_transform
                                          ? spline_transform_multiply (tf, ch->extra_transform)
                                          : tf;
                ch->has_extra_transform = TRUE;
              }
              g_ptr_array_add (released, g_strdup (ch->id));
              g_ptr_array_add (new_list, ch);
            }
          } else {
            g_ptr_array_add (new_list, spline_element_copy (g_ptr_array_index (l->children, j)));
          }
        }
        g_ptr_array_unref (l->children);
        l->children = new_list;
        doc->modified = TRUE;
        return released;
      }
    }
  }
  return released;
}

static void
reassign_ids_recursive (SplineDocument *doc, SplineElement *el)
{
  g_free (el->id);
  g_autofree char *pfx = g_ascii_strdown (spline_element_type_label (el), -1);
  el->id = spline_document_next_id (doc, pfx);
  if (el->type == SPLINE_ELEM_GROUP) {
    for (guint i = 0; i < el->data.group.children->len; i++)
      reassign_ids_recursive (doc, g_ptr_array_index (el->data.group.children, i));
  }
}

GPtrArray *
spline_document_duplicate (SplineDocument *doc, GHashTable *ids, double dx, double dy)
{
  GPtrArray *new_ids = g_ptr_array_new_with_free_func (g_free);
  for (guint li = 0; li < doc->layers->len; li++) {
    SplineLayer *l = g_ptr_array_index (doc->layers, li);
    guint orig_len = l->children->len;
    for (guint i = 0; i < orig_len; i++) {
      SplineElement *el = g_ptr_array_index (l->children, i);
      if (g_hash_table_contains (ids, el->id)) {
        SplineElement *clone = spline_element_copy (el);
        reassign_ids_recursive (doc, clone);
        g_autofree char *old_name = clone->name;
        clone->name = g_strdup_printf ("%s Copy", (old_name && *old_name) ? old_name : clone->id);
        spline_element_translate (clone, dx, dy);
        g_ptr_array_add (new_ids, g_strdup (clone->id));
        g_ptr_array_add (l->children, clone);
      }
    }
  }
  if (new_ids->len > 0) doc->modified = TRUE;
  return new_ids;
}

GPtrArray *
spline_document_convert_to_path (SplineDocument *doc, GHashTable *ids)
{
  GPtrArray *converted = g_ptr_array_new_with_free_func (g_free);
  for (guint li = 0; li < doc->layers->len; li++) {
    SplineLayer *l = g_ptr_array_index (doc->layers, li);
    for (guint i = 0; i < l->children->len; i++) {
      SplineElement *el = g_ptr_array_index (l->children, i);
      if (g_hash_table_contains (ids, el->id)) {
        SplineElement *p = spline_element_to_path (el);
        if (p) {
          g_ptr_array_add (converted, g_strdup (p->id));
          spline_element_free (el);
          l->children->pdata[i] = p;
        }
      }
    }
  }
  if (converted->len > 0) doc->modified = TRUE;
  return converted;
}

void
spline_document_snap_point (const SplineDocument *doc,
                          double x,
                          double y,
                          GHashTable *exclude_ids,
                          double *out_x,
                          double *out_y,
                          GArray *out_guides)
{
  double sx = x, sy = y;
  if (doc->snap_to_grid && doc->grid_size > 0.0) {
    sx = round (x / doc->grid_size) * doc->grid_size;
    sy = round (y / doc->grid_size) * doc->grid_size;
  }
  if (doc->snap_to_objects) {
    double tol = 6.0;
    double best_dx = tol + 1.0, best_dy = tol + 1.0;
    SplineGuideLine gx = { 0 }, gy = { 0 };
    gboolean has_gx = FALSE, has_gy = FALSE;

    double art_x[3] = { 0.0, doc->width * 0.5, doc->width };
    double art_y[3] = { 0.0, doc->height * 0.5, doc->height };
    for (int k = 0; k < 3; k++) {
      double d = fabs (x - art_x[k]);
      if (d < best_dx && d <= tol) {
        best_dx = d; sx = art_x[k];
        gx = (SplineGuideLine) { 'v', art_x[k], 0.0, doc->height }; has_gx = TRUE;
      }
      d = fabs (y - art_y[k]);
      if (d < best_dy && d <= tol) {
        best_dy = d; sy = art_y[k];
        gy = (SplineGuideLine) { 'h', art_y[k], 0.0, doc->width }; has_gy = TRUE;
      }
    }

    for (guint li = 0; li < doc->layers->len; li++) {
      const SplineLayer *l = g_ptr_array_index (doc->layers, li);
      if (!l->visible) continue;
      for (guint ei = 0; ei < l->children->len; ei++) {
        const SplineElement *el = g_ptr_array_index (l->children, ei);
        if (!el->visible || (exclude_ids && g_hash_table_contains (exclude_ids, el->id)))
          continue;
        SplineRect b = spline_element_world_bbox (el, NULL);
        double xs[3] = { b.x, b.x + b.w * 0.5, b.x + b.w };
        double ys[3] = { b.y, b.y + b.h * 0.5, b.y + b.h };
        for (int k = 0; k < 3; k++) {
          double d = fabs (x - xs[k]);
          if (d < best_dx && d <= tol) {
            best_dx = d; sx = xs[k];
            gx = (SplineGuideLine) { 'v', xs[k], MIN (y, b.y) - 10, MAX (y, b.y + b.h) + 10 };
            has_gx = TRUE;
          }
          d = fabs (y - ys[k]);
          if (d < best_dy && d <= tol) {
            best_dy = d; sy = ys[k];
            gy = (SplineGuideLine) { 'h', ys[k], MIN (x, b.x) - 10, MAX (x, b.x + b.w) + 10 };
            has_gy = TRUE;
          }
        }
      }
    }
    if (out_guides) {
      if (has_gx) g_array_append_val (out_guides, gx);
      if (has_gy) g_array_append_val (out_guides, gy);
    }
  }
  if (out_x) *out_x = sx;
  if (out_y) *out_y = sy;
}

void
spline_document_snap_rect_move (const SplineDocument *doc,
                              SplineRect rect,
                              GHashTable *exclude_ids,
                              double *out_dx,
                              double *out_dy,
                              GArray *out_guides)
{
  double dx = 0.0, dy = 0.0;
  if (doc->snap_to_grid && doc->grid_size > 0.0) {
    dx = round (rect.x / doc->grid_size) * doc->grid_size - rect.x;
    dy = round (rect.y / doc->grid_size) * doc->grid_size - rect.y;
  }
  if (doc->snap_to_objects) {
    double tol = 6.0;
    double best_dx = tol + 1.0, best_dy = tol + 1.0;
    SplineGuideLine gx = { 0 }, gy = { 0 };
    gboolean has_gx = FALSE, has_gy = FALSE;

    double mx[3] = { rect.x, rect.x + rect.w * 0.5, rect.x + rect.w };
    double my[3] = { rect.y, rect.y + rect.h * 0.5, rect.y + rect.h };
    double art_x[3] = { 0.0, doc->width * 0.5, doc->width };
    double art_y[3] = { 0.0, doc->height * 0.5, doc->height };

    for (int m = 0; m < 3; m++) {
      for (int k = 0; k < 3; k++) {
        double d = fabs (art_x[k] - mx[m]);
        if (d < best_dx && d <= tol) {
          best_dx = d; dx = art_x[k] - mx[m];
          gx = (SplineGuideLine) { 'v', art_x[k], 0.0, doc->height }; has_gx = TRUE;
        }
        d = fabs (art_y[k] - my[m]);
        if (d < best_dy && d <= tol) {
          best_dy = d; dy = art_y[k] - my[m];
          gy = (SplineGuideLine) { 'h', art_y[k], 0.0, doc->width }; has_gy = TRUE;
        }
      }
    }

    for (guint li = 0; li < doc->layers->len; li++) {
      const SplineLayer *l = g_ptr_array_index (doc->layers, li);
      if (!l->visible) continue;
      for (guint ei = 0; ei < l->children->len; ei++) {
        const SplineElement *el = g_ptr_array_index (l->children, ei);
        if (!el->visible || (exclude_ids && g_hash_table_contains (exclude_ids, el->id)))
          continue;
        SplineRect b = spline_element_world_bbox (el, NULL);
        double xs[3] = { b.x, b.x + b.w * 0.5, b.x + b.w };
        double ys[3] = { b.y, b.y + b.h * 0.5, b.y + b.h };
        for (int m = 0; m < 3; m++) {
          for (int k = 0; k < 3; k++) {
            double d = fabs (xs[k] - mx[m]);
            if (d < best_dx && d <= tol) {
              best_dx = d; dx = xs[k] - mx[m];
              gx = (SplineGuideLine) { 'v', xs[k], MIN (rect.y, b.y) - 8, MAX (rect.y + rect.h, b.y + b.h) + 8 };
              has_gx = TRUE;
            }
            d = fabs (ys[k] - my[m]);
            if (d < best_dy && d <= tol) {
              best_dy = d; dy = ys[k] - my[m];
              gy = (SplineGuideLine) { 'h', ys[k], MIN (rect.x, b.x) - 8, MAX (rect.x + rect.w, b.x + b.w) + 8 };
              has_gy = TRUE;
            }
          }
        }
      }
    }
    if (out_guides) {
      if (has_gx) g_array_append_val (out_guides, gx);
      if (has_gy) g_array_append_val (out_guides, gy);
    }
  }
  if (out_dx) *out_dx = dx;
  if (out_dy) *out_dy = dy;
}

/* ============================================================================
 * Undo / Redo Snapshot Stack
 * ============================================================================ */

static HistorySnapshot *
capture_snapshot (const SplineDocument *doc, const char *label, const char *coalesce_key)
{
  HistorySnapshot *s = g_new0 (HistorySnapshot, 1);
  s->width = doc->width;
  s->height = doc->height;
  s->background = g_strdup (doc->background);
  s->layers = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_layer_free);
  for (guint i = 0; i < doc->layers->len; i++)
    g_ptr_array_add (s->layers, spline_layer_copy (g_ptr_array_index (doc->layers, i)));
  s->active_layer_id = g_strdup (doc->active_layer_id);
  s->grid_size = doc->grid_size;
  s->show_grid = doc->show_grid;
  s->snap_to_grid = doc->snap_to_grid;
  s->snap_to_objects = doc->snap_to_objects;
  s->id_counter = doc->id_counter;
  s->label = g_strdup (label ? label : "Edit");
  s->coalesce_key = g_strdup (coalesce_key);
  s->timestamp_us = g_get_monotonic_time ();
  return s;
}

static void
apply_snapshot (SplineDocument *doc, const HistorySnapshot *s)
{
  doc->width = s->width;
  doc->height = s->height;
  g_free (doc->background);
  doc->background = g_strdup (s->background);
  g_ptr_array_unref (doc->layers);
  doc->layers = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_layer_free);
  for (guint i = 0; i < s->layers->len; i++)
    g_ptr_array_add (doc->layers, spline_layer_copy (g_ptr_array_index (s->layers, i)));
  g_free (doc->active_layer_id);
  doc->active_layer_id = g_strdup (s->active_layer_id);
  doc->grid_size = s->grid_size;
  doc->show_grid = s->show_grid;
  doc->snap_to_grid = s->snap_to_grid;
  doc->snap_to_objects = s->snap_to_objects;
  doc->id_counter = s->id_counter;
  doc->modified = TRUE;
}

void
spline_document_push_undo (SplineDocument *doc, const char *label, const char *coalesce_key)
{
  if (!doc) return;
  gint64 now = g_get_monotonic_time ();
  if (coalesce_key && doc->undo_stack->len > 0) {
    HistorySnapshot *top = g_ptr_array_index (doc->undo_stack, doc->undo_stack->len - 1);
    if (top->coalesce_key && g_strcmp0 (top->coalesce_key, coalesce_key) == 0 &&
        (now - top->timestamp_us) < 800000) {
      top->timestamp_us = now;
      g_free (top->label);
      top->label = g_strdup (label ? label : "Edit");
      g_ptr_array_set_size (doc->redo_stack, 0);
      return;
    }
  }
  g_ptr_array_add (doc->undo_stack, capture_snapshot (doc, label, coalesce_key));
  if (doc->undo_stack->len > MAX_UNDO_DEPTH)
    g_ptr_array_remove_index (doc->undo_stack, 0);
  g_ptr_array_set_size (doc->redo_stack, 0);
}

char *
spline_document_undo (SplineDocument *doc)
{
  if (!doc || doc->undo_stack->len == 0) return NULL;
  guint idx = doc->undo_stack->len - 1;
  HistorySnapshot *snap = g_ptr_array_index (doc->undo_stack, idx);
  char *lbl = g_strdup (snap->label);
  g_ptr_array_add (doc->redo_stack, capture_snapshot (doc, snap->label, NULL));
  apply_snapshot (doc, snap);
  g_ptr_array_remove_index (doc->undo_stack, idx);
  return lbl;
}

char *
spline_document_redo (SplineDocument *doc)
{
  if (!doc || doc->redo_stack->len == 0) return NULL;
  guint idx = doc->redo_stack->len - 1;
  HistorySnapshot *snap = g_ptr_array_index (doc->redo_stack, idx);
  char *lbl = g_strdup (snap->label);
  g_ptr_array_add (doc->undo_stack, capture_snapshot (doc, snap->label, NULL));
  apply_snapshot (doc, snap);
  g_ptr_array_remove_index (doc->redo_stack, idx);
  return lbl;
}

gboolean spline_document_can_undo (const SplineDocument *doc) { return doc && doc->undo_stack->len > 0; }
gboolean spline_document_can_redo (const SplineDocument *doc) { return doc && doc->redo_stack->len > 0; }

const char *
spline_document_undo_label (const SplineDocument *doc)
{
  if (!doc || doc->undo_stack->len == 0) return "";
  const HistorySnapshot *s = g_ptr_array_index (doc->undo_stack, doc->undo_stack->len - 1);
  return s->label ? s->label : "";
}

const char *
spline_document_redo_label (const SplineDocument *doc)
{
  if (!doc || doc->redo_stack->len == 0) return "";
  const HistorySnapshot *s = g_ptr_array_index (doc->redo_stack, doc->redo_stack->len - 1);
  return s->label ? s->label : "";
}

void
spline_document_clear_history (SplineDocument *doc)
{
  if (!doc) return;
  g_ptr_array_set_size (doc->undo_stack, 0);
  g_ptr_array_set_size (doc->redo_stack, 0);
}
