#include "spline-io.h"

#include <ctype.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <math.h>
#include <string.h>

#include "spline-geometry.h"
#include "spline-renderer.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void
append_fmt (GString *s, double v)
{
  if (fabs (v) < 1e-6) {
    g_string_append_c (s, '0');
    return;
  }
  double r = round (v);
  if (fabs (v - r) < 1e-5) {
    g_string_append_printf (s, "%ld", (long) r);
    return;
  }
  char buf[64];
  g_ascii_formatd (buf, sizeof (buf), "%.4f", v);
  size_t len = strlen (buf);
  while (len > 0 && buf[len - 1] == '0') len--;
  if (len > 0 && buf[len - 1] == '.') len--;
  buf[len] = '\0';
  g_string_append (s, buf);
}

static char *
fmt_num (double v)
{
  GString *s = g_string_new ("");
  append_fmt (s, v);
  return g_string_free (s, FALSE);
}

static void
xml_set_fmt (xmlNodePtr node, const char *attr, double val)
{
  g_autofree char *s = fmt_num (val);
  xmlSetProp (node, BAD_CAST attr, BAD_CAST s);
}

/* ============================================================================
 * Path 'd' Serializer & Full SVG Path Parser
 * ============================================================================ */

char *
spline_io_subpaths_to_d (const GPtrArray *subpaths)
{
  GString *s = g_string_new ("");
  for (guint si = 0; si < subpaths->len; si++) {
    const SplineSubPath *sp = g_ptr_array_index ((GPtrArray *) subpaths, si);
    guint n = sp->nodes->len;
    if (n == 0) continue;
    if (s->len > 0) g_string_append_c (s, ' ');
    SplinePathNode n0 = g_array_index (sp->nodes, SplinePathNode, 0);
    g_string_append (s, "M ");
    append_fmt (s, n0.x);
    g_string_append_c (s, ' ');
    append_fmt (s, n0.y);

    guint segs = sp->closed ? n : (n - 1);
    for (guint i = 0; i < segs; i++) {
      SplinePathNode a = g_array_index (sp->nodes, SplinePathNode, i);
      SplinePathNode b = g_array_index (sp->nodes, SplinePathNode, (i + 1) % n);
      if (!a.has_out && !b.has_in) {
        if (i + 1 < n) {
          g_string_append (s, " L ");
          append_fmt (s, b.x);
          g_string_append_c (s, ' ');
          append_fmt (s, b.y);
        }
      } else {
        double c1x = a.has_out ? a.out_x : a.x;
        double c1y = a.has_out ? a.out_y : a.y;
        double c2x = b.has_in ? b.in_x : b.x;
        double c2y = b.has_in ? b.in_y : b.y;
        g_string_append (s, " C ");
        append_fmt (s, c1x); g_string_append_c (s, ' ');
        append_fmt (s, c1y); g_string_append (s, ", ");
        append_fmt (s, c2x); g_string_append_c (s, ' ');
        append_fmt (s, c2y); g_string_append (s, ", ");
        append_fmt (s, b.x); g_string_append_c (s, ' ');
        append_fmt (s, b.y);
      }
    }
    if (sp->closed)
      g_string_append (s, " Z");
  }
  return g_string_free (s, FALSE);
}

static void
skip_ws_comma (const char **p)
{
  while (**p && (g_ascii_isspace (**p) || **p == ','))
    (*p)++;
}

static gboolean
has_next_num (const char *p)
{
  skip_ws_comma (&p);
  return *p && (g_ascii_isdigit (*p) || *p == '+' || *p == '-' || *p == '.');
}

static double
read_next_num (const char **p)
{
  skip_ws_comma (p);
  char *end = NULL;
  double v = g_ascii_strtod (*p, &end);
  if (end != *p) *p = end;
  return v;
}

static int
read_next_flag (const char **p)
{
  skip_ws_comma (p);
  if (**p == '0' || **p == '1') {
    int f = (**p == '1');
    (*p)++;
    return f;
  }
  return read_next_num (p) != 0.0;
}

GPtrArray *
spline_io_parse_path_d (const char *d)
{
  GPtrArray *sps = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_subpath_free);
  if (!d || !*d) return sps;

  SplineSubPath *cur = NULL;
  double cx = 0.0, cy = 0.0, sx = 0.0, sy = 0.0;
  gboolean has_cubic_ctrl = FALSE;
  double lcx = 0.0, lcy = 0.0;
  gboolean has_quad_ctrl = FALSE;
  double lqx = 0.0, lqy = 0.0;
  char cmd = 0;

  const char *p = d;
  while (*p) {
    skip_ws_comma (&p);
    if (!*p) break;
    if (g_ascii_isalpha (*p)) {
      cmd = *p++;
    } else {
      if (cmd == 'M') cmd = 'L';
      else if (cmd == 'm') cmd = 'l';
    }

    if (cmd == 'M' || cmd == 'm') {
      gboolean first = TRUE;
      while (has_next_num (p)) {
        double nx = read_next_num (&p) + (cmd == 'm' ? cx : 0.0);
        double ny = read_next_num (&p) + (cmd == 'm' ? cy : 0.0);
        if (first) {
          cur = spline_subpath_new (FALSE);
          SplinePathNode nd = { .x = nx, .y = ny };
          g_array_append_val (cur->nodes, nd);
          g_ptr_array_add (sps, cur);
          cx = sx = nx;
          cy = sy = ny;
          first = FALSE;
        } else {
          SplinePathNode nd = { .x = nx, .y = ny };
          g_array_append_val (cur->nodes, nd);
          cx = nx; cy = ny;
        }
      }
      has_cubic_ctrl = has_quad_ctrl = FALSE;
    } else if (cmd == 'L' || cmd == 'l') {
      while (has_next_num (p)) {
        double nx = read_next_num (&p) + (cmd == 'l' ? cx : 0.0);
        double ny = read_next_num (&p) + (cmd == 'l' ? cy : 0.0);
        if (!cur) { cur = spline_subpath_new (FALSE); g_ptr_array_add (sps, cur); }
        SplinePathNode nd = { .x = nx, .y = ny };
        g_array_append_val (cur->nodes, nd);
        cx = nx; cy = ny;
      }
      has_cubic_ctrl = has_quad_ctrl = FALSE;
    } else if (cmd == 'H' || cmd == 'h') {
      while (has_next_num (p)) {
        double nx = read_next_num (&p) + (cmd == 'h' ? cx : 0.0);
        if (!cur) { cur = spline_subpath_new (FALSE); g_ptr_array_add (sps, cur); }
        SplinePathNode nd = { .x = nx, .y = cy };
        g_array_append_val (cur->nodes, nd);
        cx = nx;
      }
      has_cubic_ctrl = has_quad_ctrl = FALSE;
    } else if (cmd == 'V' || cmd == 'v') {
      while (has_next_num (p)) {
        double ny = read_next_num (&p) + (cmd == 'v' ? cy : 0.0);
        if (!cur) { cur = spline_subpath_new (FALSE); g_ptr_array_add (sps, cur); }
        SplinePathNode nd = { .x = cx, .y = ny };
        g_array_append_val (cur->nodes, nd);
        cy = ny;
      }
      has_cubic_ctrl = has_quad_ctrl = FALSE;
    } else if (cmd == 'C' || cmd == 'c') {
      while (has_next_num (p)) {
        gboolean rel = (cmd == 'c');
        double c1x = read_next_num (&p) + (rel ? cx : 0.0);
        double c1y = read_next_num (&p) + (rel ? cy : 0.0);
        double c2x = read_next_num (&p) + (rel ? cx : 0.0);
        double c2y = read_next_num (&p) + (rel ? cy : 0.0);
        double nx = read_next_num (&p) + (rel ? cx : 0.0);
        double ny = read_next_num (&p) + (rel ? cy : 0.0);
        if (!cur) {
          cur = spline_subpath_new (FALSE);
          SplinePathNode st = { .x = cx, .y = cy };
          g_array_append_val (cur->nodes, st);
          g_ptr_array_add (sps, cur);
        }
        SplinePathNode *prev = &g_array_index (cur->nodes, SplinePathNode, cur->nodes->len - 1);
        prev->has_out = TRUE; prev->out_x = c1x; prev->out_y = c1y;
        SplinePathNode nd = { .x = nx, .y = ny, .has_in = TRUE, .in_x = c2x, .in_y = c2y };
        g_array_append_val (cur->nodes, nd);
        cx = nx; cy = ny;
        lcx = c2x; lcy = c2y;
        has_cubic_ctrl = TRUE;
      }
      has_quad_ctrl = FALSE;
    } else if (cmd == 'S' || cmd == 's') {
      while (has_next_num (p)) {
        gboolean rel = (cmd == 's');
        double c1x = has_cubic_ctrl ? (2.0 * cx - lcx) : cx;
        double c1y = has_cubic_ctrl ? (2.0 * cy - lcy) : cy;
        double c2x = read_next_num (&p) + (rel ? cx : 0.0);
        double c2y = read_next_num (&p) + (rel ? cy : 0.0);
        double nx = read_next_num (&p) + (rel ? cx : 0.0);
        double ny = read_next_num (&p) + (rel ? cy : 0.0);
        if (!cur) {
          cur = spline_subpath_new (FALSE);
          SplinePathNode st = { .x = cx, .y = cy };
          g_array_append_val (cur->nodes, st);
          g_ptr_array_add (sps, cur);
        }
        SplinePathNode *prev = &g_array_index (cur->nodes, SplinePathNode, cur->nodes->len - 1);
        prev->has_out = TRUE; prev->out_x = c1x; prev->out_y = c1y;
        SplinePathNode nd = { .x = nx, .y = ny, .has_in = TRUE, .in_x = c2x, .in_y = c2y };
        g_array_append_val (cur->nodes, nd);
        cx = nx; cy = ny;
        lcx = c2x; lcy = c2y;
        has_cubic_ctrl = TRUE;
      }
      has_quad_ctrl = FALSE;
    } else if (cmd == 'Q' || cmd == 'q') {
      while (has_next_num (p)) {
        gboolean rel = (cmd == 'q');
        double qx = read_next_num (&p) + (rel ? cx : 0.0);
        double qy = read_next_num (&p) + (rel ? cy : 0.0);
        double nx = read_next_num (&p) + (rel ? cx : 0.0);
        double ny = read_next_num (&p) + (rel ? cy : 0.0);
        double c1x = cx + (2.0 / 3.0) * (qx - cx);
        double c1y = cy + (2.0 / 3.0) * (qy - cy);
        double c2x = nx + (2.0 / 3.0) * (qx - nx);
        double c2y = ny + (2.0 / 3.0) * (qy - ny);
        if (!cur) {
          cur = spline_subpath_new (FALSE);
          SplinePathNode st = { .x = cx, .y = cy };
          g_array_append_val (cur->nodes, st);
          g_ptr_array_add (sps, cur);
        }
        SplinePathNode *prev = &g_array_index (cur->nodes, SplinePathNode, cur->nodes->len - 1);
        prev->has_out = TRUE; prev->out_x = c1x; prev->out_y = c1y;
        SplinePathNode nd = { .x = nx, .y = ny, .has_in = TRUE, .in_x = c2x, .in_y = c2y };
        g_array_append_val (cur->nodes, nd);
        cx = nx; cy = ny;
        lqx = qx; lqy = qy;
        has_quad_ctrl = TRUE;
      }
      has_cubic_ctrl = FALSE;
    } else if (cmd == 'T' || cmd == 't') {
      while (has_next_num (p)) {
        gboolean rel = (cmd == 't');
        double qx = has_quad_ctrl ? (2.0 * cx - lqx) : cx;
        double qy = has_quad_ctrl ? (2.0 * cy - lqy) : cy;
        double nx = read_next_num (&p) + (rel ? cx : 0.0);
        double ny = read_next_num (&p) + (rel ? cy : 0.0);
        double c1x = cx + (2.0 / 3.0) * (qx - cx);
        double c1y = cy + (2.0 / 3.0) * (qy - cy);
        double c2x = nx + (2.0 / 3.0) * (qx - nx);
        double c2y = ny + (2.0 / 3.0) * (qy - ny);
        if (!cur) {
          cur = spline_subpath_new (FALSE);
          SplinePathNode st = { .x = cx, .y = cy };
          g_array_append_val (cur->nodes, st);
          g_ptr_array_add (sps, cur);
        }
        SplinePathNode *prev = &g_array_index (cur->nodes, SplinePathNode, cur->nodes->len - 1);
        prev->has_out = TRUE; prev->out_x = c1x; prev->out_y = c1y;
        SplinePathNode nd = { .x = nx, .y = ny, .has_in = TRUE, .in_x = c2x, .in_y = c2y };
        g_array_append_val (cur->nodes, nd);
        cx = nx; cy = ny;
        lqx = qx; lqy = qy;
        has_quad_ctrl = TRUE;
      }
      has_cubic_ctrl = FALSE;
    } else if (cmd == 'A' || cmd == 'a') {
      while (has_next_num (p)) {
        gboolean rel = (cmd == 'a');
        double rx = read_next_num (&p);
        double ry = read_next_num (&p);
        double rot = read_next_num (&p);
        gboolean large = read_next_flag (&p);
        gboolean sweep = read_next_flag (&p);
        double nx = read_next_num (&p) + (rel ? cx : 0.0);
        double ny = read_next_num (&p) + (rel ? cy : 0.0);
        g_autoptr (GArray) cubics = spline_arc_to_cubics (cx, cy, rx, ry, rot, large, sweep, nx, ny);
        if (!cur) {
          cur = spline_subpath_new (FALSE);
          SplinePathNode st = { .x = cx, .y = cy };
          g_array_append_val (cur->nodes, st);
          g_ptr_array_add (sps, cur);
        }
        for (guint k = 0; k + 2 < cubics->len; k += 3) {
          SplinePoint c1 = g_array_index (cubics, SplinePoint, k);
          SplinePoint c2 = g_array_index (cubics, SplinePoint, k + 1);
          SplinePoint end = g_array_index (cubics, SplinePoint, k + 2);
          SplinePathNode *prev = &g_array_index (cur->nodes, SplinePathNode, cur->nodes->len - 1);
          prev->has_out = TRUE; prev->out_x = c1.x; prev->out_y = c1.y;
          SplinePathNode nd = { .x = end.x, .y = end.y, .has_in = TRUE, .in_x = c2.x, .in_y = c2.y };
          g_array_append_val (cur->nodes, nd);
          cx = end.x; cy = end.y;
        }
      }
      has_cubic_ctrl = has_quad_ctrl = FALSE;
    } else if (cmd == 'Z' || cmd == 'z') {
      if (cur && cur->nodes->len > 1) {
        SplinePathNode *first = &g_array_index (cur->nodes, SplinePathNode, 0);
        SplinePathNode *last = &g_array_index (cur->nodes, SplinePathNode, cur->nodes->len - 1);
        if (hypot (first->x - last->x, first->y - last->y) < 1e-4) {
          if (last->has_in && !first->has_in) {
            first->has_in = TRUE;
            first->in_x = last->in_x;
            first->in_y = last->in_y;
          }
          g_array_set_size (cur->nodes, cur->nodes->len - 1);
        }
      }
      if (cur) cur->closed = TRUE;
      cx = sx; cy = sy;
      has_cubic_ctrl = has_quad_ctrl = FALSE;
    } else {
      break;
    }
  }
  return sps;
}

/* ============================================================================
 * Export SVG
 * ============================================================================ */

static const char *
marker_name (SplineMarkerType m)
{
  switch (m) {
    case SPLINE_MARKER_ARROW:   return "arrow";
    case SPLINE_MARKER_DOT:     return "dot";
    case SPLINE_MARKER_DIAMOND: return "diamond";
    default:                    return "none";
  }
}

static char *
ensure_marker_def (xmlNodePtr defs, SplineMarkerType mtype, const char *pos, const char *hex)
{
  char *mid = g_strdup_printf ("marker-%s-%s-%s", pos, marker_name (mtype), hex[0] == '#' ? hex + 1 : hex);
  for (xmlNodePtr ch = defs->children; ch; ch = ch->next) {
    if (ch->type == XML_ELEMENT_NODE) {
      xmlChar *eid = xmlGetProp (ch, BAD_CAST "id");
      if (eid && g_strcmp0 ((const char *) eid, mid) == 0) {
        xmlFree (eid);
        return mid;
      }
      xmlFree (eid);
    }
  }
  xmlNodePtr m = xmlNewChild (defs, NULL, BAD_CAST "marker", NULL);
  xmlSetProp (m, BAD_CAST "id", BAD_CAST mid);
  xmlSetProp (m, BAD_CAST "markerUnits", BAD_CAST "strokeWidth");
  xmlSetProp (m, BAD_CAST "orient", BAD_CAST (g_strcmp0 (pos, "start") == 0 ? "auto-start-reverse" : "auto"));
  if (mtype == SPLINE_MARKER_ARROW) {
    xmlSetProp (m, BAD_CAST "viewBox", BAD_CAST "0 0 10 10");
    xmlSetProp (m, BAD_CAST "refX", BAD_CAST "8");
    xmlSetProp (m, BAD_CAST "refY", BAD_CAST "5");
    xmlSetProp (m, BAD_CAST "markerWidth", BAD_CAST "6");
    xmlSetProp (m, BAD_CAST "markerHeight", BAD_CAST "6");
    xmlNodePtr p = xmlNewChild (m, NULL, BAD_CAST "path", NULL);
    xmlSetProp (p, BAD_CAST "d", BAD_CAST "M 0 1 L 9 5 L 0 9 z");
    xmlSetProp (p, BAD_CAST "fill", BAD_CAST hex);
  } else if (mtype == SPLINE_MARKER_DOT) {
    xmlSetProp (m, BAD_CAST "viewBox", BAD_CAST "0 0 10 10");
    xmlSetProp (m, BAD_CAST "refX", BAD_CAST "5");
    xmlSetProp (m, BAD_CAST "refY", BAD_CAST "5");
    xmlSetProp (m, BAD_CAST "markerWidth", BAD_CAST "5");
    xmlSetProp (m, BAD_CAST "markerHeight", BAD_CAST "5");
    xmlNodePtr c = xmlNewChild (m, NULL, BAD_CAST "circle", NULL);
    xmlSetProp (c, BAD_CAST "cx", BAD_CAST "5");
    xmlSetProp (c, BAD_CAST "cy", BAD_CAST "5");
    xmlSetProp (c, BAD_CAST "r", BAD_CAST "4");
    xmlSetProp (c, BAD_CAST "fill", BAD_CAST hex);
  } else if (mtype == SPLINE_MARKER_DIAMOND) {
    xmlSetProp (m, BAD_CAST "viewBox", BAD_CAST "0 0 10 10");
    xmlSetProp (m, BAD_CAST "refX", BAD_CAST "5");
    xmlSetProp (m, BAD_CAST "refY", BAD_CAST "5");
    xmlSetProp (m, BAD_CAST "markerWidth", BAD_CAST "6");
    xmlSetProp (m, BAD_CAST "markerHeight", BAD_CAST "6");
    xmlNodePtr p = xmlNewChild (m, NULL, BAD_CAST "path", NULL);
    xmlSetProp (p, BAD_CAST "d", BAD_CAST "M 5 0 L 10 5 L 5 10 L 0 5 z");
    xmlSetProp (p, BAD_CAST "fill", BAD_CAST hex);
  }
  return mid;
}

static void
apply_style_xml (xmlNodePtr node, xmlNodePtr defs, int *grad_counter, const SplineElement *el)
{
  const SplineStyle *st = &el->style;
  char hex[16];
  if (st->fill.kind == SPLINE_FILL_NONE) {
    xmlSetProp (node, BAD_CAST "fill", BAD_CAST "none");
  } else if (st->fill.kind == SPLINE_FILL_SOLID) {
    spline_color_to_hex (st->fill.color, FALSE, hex, sizeof (hex));
    xmlSetProp (node, BAD_CAST "fill", BAD_CAST hex);
    if (st->fill.color.a < 0.999)
      xml_set_fmt (node, "fill-opacity", st->fill.color.a);
  } else if (st->fill.kind == SPLINE_FILL_LINEAR) {
    (*grad_counter)++;
    g_autofree char *gid = g_strdup_printf ("grad-%d", *grad_counter);
    double rad = st->fill.linear.angle * (M_PI / 180.0);
    double dx = cos (rad) * 0.5, dy = sin (rad) * 0.5;
    xmlNodePtr lg = xmlNewChild (defs, NULL, BAD_CAST "linearGradient", NULL);
    xmlSetProp (lg, BAD_CAST "id", BAD_CAST gid);
    xml_set_fmt (lg, "x1", 0.5 - dx);
    xml_set_fmt (lg, "y1", 0.5 - dy);
    xml_set_fmt (lg, "x2", 0.5 + dx);
    xml_set_fmt (lg, "y2", 0.5 + dy);
    xml_set_fmt (lg, "data-angle", st->fill.linear.angle);
    for (guint i = 0; i < st->fill.linear.stops->len; i++) {
      SplineGradStop s = g_array_index (st->fill.linear.stops, SplineGradStop, i);
      xmlNodePtr sn = xmlNewChild (lg, NULL, BAD_CAST "stop", NULL);
      g_autofree char *off = fmt_num (s.offset * 100.0);
      g_autofree char *off_pct = g_strdup_printf ("%s%%", off);
      xmlSetProp (sn, BAD_CAST "offset", BAD_CAST off_pct);
      spline_color_to_hex (s.color, FALSE, hex, sizeof (hex));
      xmlSetProp (sn, BAD_CAST "stop-color", BAD_CAST hex);
      if (s.color.a < 0.999) xml_set_fmt (sn, "stop-opacity", s.color.a);
    }
    g_autofree char *url = g_strdup_printf ("url(#%s)", gid);
    xmlSetProp (node, BAD_CAST "fill", BAD_CAST url);
  } else if (st->fill.kind == SPLINE_FILL_RADIAL) {
    (*grad_counter)++;
    g_autofree char *gid = g_strdup_printf ("grad-%d", *grad_counter);
    xmlNodePtr rg = xmlNewChild (defs, NULL, BAD_CAST "radialGradient", NULL);
    xmlSetProp (rg, BAD_CAST "id", BAD_CAST gid);
    xml_set_fmt (rg, "cx", st->fill.radial.cx);
    xml_set_fmt (rg, "cy", st->fill.radial.cy);
    xml_set_fmt (rg, "r", st->fill.radial.r);
    for (guint i = 0; i < st->fill.radial.stops->len; i++) {
      SplineGradStop s = g_array_index (st->fill.radial.stops, SplineGradStop, i);
      xmlNodePtr sn = xmlNewChild (rg, NULL, BAD_CAST "stop", NULL);
      g_autofree char *off = fmt_num (s.offset * 100.0);
      g_autofree char *off_pct = g_strdup_printf ("%s%%", off);
      xmlSetProp (sn, BAD_CAST "offset", BAD_CAST off_pct);
      spline_color_to_hex (s.color, FALSE, hex, sizeof (hex));
      xmlSetProp (sn, BAD_CAST "stop-color", BAD_CAST hex);
      if (s.color.a < 0.999) xml_set_fmt (sn, "stop-opacity", s.color.a);
    }
    g_autofree char *url = g_strdup_printf ("url(#%s)", gid);
    xmlSetProp (node, BAD_CAST "fill", BAD_CAST url);
  }

  const SplineStrokeStyle *sk = &st->stroke;
  if (sk->enabled && sk->width > 0.0) {
    spline_color_to_hex (sk->color, FALSE, hex, sizeof (hex));
    xmlSetProp (node, BAD_CAST "stroke", BAD_CAST hex);
    xml_set_fmt (node, "stroke-width", sk->width);
    double eff_a = sk->color.a * sk->opacity;
    if (eff_a < 0.999) xml_set_fmt (node, "stroke-opacity", eff_a);
    if (sk->linecap != SPLINE_CAP_BUTT)
      xmlSetProp (node, BAD_CAST "stroke-linecap",
                  BAD_CAST (sk->linecap == SPLINE_CAP_ROUND ? "round" : "square"));
    if (sk->linejoin != SPLINE_JOIN_MITER)
      xmlSetProp (node, BAD_CAST "stroke-linejoin",
                  BAD_CAST (sk->linejoin == SPLINE_JOIN_ROUND ? "round" : "bevel"));
    if (sk->dash_preset == SPLINE_DASH_DASHED)
      xmlSetProp (node, BAD_CAST "stroke-dasharray", BAD_CAST "10,6");
    else if (sk->dash_preset == SPLINE_DASH_DOTTED)
      xmlSetProp (node, BAD_CAST "stroke-dasharray", BAD_CAST "2,5");
    else if (sk->dash_preset == SPLINE_DASH_DASH_DOT)
      xmlSetProp (node, BAD_CAST "stroke-dasharray", BAD_CAST "10,5,2,5");
    if (sk->marker_start != SPLINE_MARKER_NONE) {
      g_autofree char *mid = ensure_marker_def (defs, sk->marker_start, "start", hex);
      g_autofree char *url = g_strdup_printf ("url(#%s)", mid);
      xmlSetProp (node, BAD_CAST "marker-start", BAD_CAST url);
    }
    if (sk->marker_end != SPLINE_MARKER_NONE) {
      g_autofree char *mid = ensure_marker_def (defs, sk->marker_end, "end", hex);
      g_autofree char *url = g_strdup_printf ("url(#%s)", mid);
      xmlSetProp (node, BAD_CAST "marker-end", BAD_CAST url);
    }
  } else {
    xmlSetProp (node, BAD_CAST "stroke", BAD_CAST "none");
  }

  if (st->opacity < 0.999) xml_set_fmt (node, "opacity", st->opacity);
  if (!el->visible) xmlSetProp (node, BAD_CAST "visibility", BAD_CAST "hidden");
  if (el->locked) xmlSetProp (node, BAD_CAST "data-locked", BAD_CAST "true");
  if (el->name && *el->name) xmlSetProp (node, BAD_CAST "data-name", BAD_CAST el->name);
  SplineTransform tf = spline_element_get_transform (el);
  if (!spline_transform_is_identity (tf)) {
    g_autofree char *tfs = spline_transform_to_svg (tf);
    xmlSetProp (node, BAD_CAST "transform", BAD_CAST tfs);
  }
}

static void
emit_element_xml (xmlNodePtr parent, xmlNodePtr defs, int *grad_counter, const SplineElement *el)
{
  if (el->type == SPLINE_ELEM_RECT) {
    xmlNodePtr n = xmlNewChild (parent, NULL, BAD_CAST "rect", NULL);
    xmlSetProp (n, BAD_CAST "id", BAD_CAST el->id);
    xml_set_fmt (n, "x", el->data.rect.x);
    xml_set_fmt (n, "y", el->data.rect.y);
    xml_set_fmt (n, "width", el->data.rect.width);
    xml_set_fmt (n, "height", el->data.rect.height);
    if (el->data.rect.rx > 0) xml_set_fmt (n, "rx", el->data.rect.rx);
    if (el->data.rect.ry > 0) xml_set_fmt (n, "ry", el->data.rect.ry);
    apply_style_xml (n, defs, grad_counter, el);
  } else if (el->type == SPLINE_ELEM_ELLIPSE) {
    if (fabs (el->data.ellipse.rx - el->data.ellipse.ry) < 1e-4) {
      xmlNodePtr n = xmlNewChild (parent, NULL, BAD_CAST "circle", NULL);
      xmlSetProp (n, BAD_CAST "id", BAD_CAST el->id);
      xml_set_fmt (n, "cx", el->data.ellipse.cx);
      xml_set_fmt (n, "cy", el->data.ellipse.cy);
      xml_set_fmt (n, "r", el->data.ellipse.rx);
      apply_style_xml (n, defs, grad_counter, el);
    } else {
      xmlNodePtr n = xmlNewChild (parent, NULL, BAD_CAST "ellipse", NULL);
      xmlSetProp (n, BAD_CAST "id", BAD_CAST el->id);
      xml_set_fmt (n, "cx", el->data.ellipse.cx);
      xml_set_fmt (n, "cy", el->data.ellipse.cy);
      xml_set_fmt (n, "rx", el->data.ellipse.rx);
      xml_set_fmt (n, "ry", el->data.ellipse.ry);
      apply_style_xml (n, defs, grad_counter, el);
    }
  } else if (el->type == SPLINE_ELEM_LINE) {
    xmlNodePtr n = xmlNewChild (parent, NULL, BAD_CAST "line", NULL);
    xmlSetProp (n, BAD_CAST "id", BAD_CAST el->id);
    xml_set_fmt (n, "x1", el->data.line.x1);
    xml_set_fmt (n, "y1", el->data.line.y1);
    xml_set_fmt (n, "x2", el->data.line.x2);
    xml_set_fmt (n, "y2", el->data.line.y2);
    apply_style_xml (n, defs, grad_counter, el);
  } else if (el->type == SPLINE_ELEM_POLYGON) {
    xmlNodePtr n = xmlNewChild (parent, NULL, BAD_CAST "polygon", NULL);
    xmlSetProp (n, BAD_CAST "id", BAD_CAST el->id);
    g_autoptr (GArray) pts = spline_polygon_compute_vertices (el);
    GString *ps = g_string_new ("");
    for (guint i = 0; i < pts->len; i++) {
      SplinePoint pt = g_array_index (pts, SplinePoint, i);
      if (i > 0) g_string_append_c (ps, ' ');
      append_fmt (ps, pt.x);
      g_string_append_c (ps, ',');
      append_fmt (ps, pt.y);
    }
    xmlSetProp (n, BAD_CAST "points", BAD_CAST ps->str);
    g_string_free (ps, TRUE);
    g_autofree char *sides = g_strdup_printf ("%d", el->data.poly.sides);
    xmlSetProp (n, BAD_CAST "data-poly-sides", BAD_CAST sides);
    if (el->data.poly.is_star) {
      xmlSetProp (n, BAD_CAST "data-poly-star", BAD_CAST "true");
      xml_set_fmt (n, "data-poly-inner", el->data.poly.inner_ratio);
    }
    apply_style_xml (n, defs, grad_counter, el);
  } else if (el->type == SPLINE_ELEM_PATH) {
    gboolean as_polyline = FALSE;
    if (el->data.path.subpaths->len == 1) {
      const SplineSubPath *sp0 = g_ptr_array_index (el->data.path.subpaths, 0);
      if (!sp0->closed && sp0->nodes->len >= 2) {
        as_polyline = TRUE;
        for (guint i = 0; i < sp0->nodes->len; i++) {
          SplinePathNode nd = g_array_index (sp0->nodes, SplinePathNode, i);
          if (nd.has_in || nd.has_out) {
            as_polyline = FALSE;
            break;
          }
        }
      }
    }
    if (as_polyline) {
      const SplineSubPath *sp0 = g_ptr_array_index (el->data.path.subpaths, 0);
      xmlNodePtr n = xmlNewChild (parent, NULL, BAD_CAST "polyline", NULL);
      xmlSetProp (n, BAD_CAST "id", BAD_CAST el->id);
      GString *ps = g_string_new ("");
      for (guint i = 0; i < sp0->nodes->len; i++) {
        SplinePathNode nd = g_array_index (sp0->nodes, SplinePathNode, i);
        if (i > 0) g_string_append_c (ps, ' ');
        append_fmt (ps, nd.x);
        g_string_append_c (ps, ',');
        append_fmt (ps, nd.y);
      }
      xmlSetProp (n, BAD_CAST "points", BAD_CAST ps->str);
      g_string_free (ps, TRUE);
      apply_style_xml (n, defs, grad_counter, el);
    } else {
      xmlNodePtr n = xmlNewChild (parent, NULL, BAD_CAST "path", NULL);
      xmlSetProp (n, BAD_CAST "id", BAD_CAST el->id);
      g_autofree char *d = spline_io_subpaths_to_d (el->data.path.subpaths);
      xmlSetProp (n, BAD_CAST "d", BAD_CAST d);
      apply_style_xml (n, defs, grad_counter, el);
    }
  } else if (el->type == SPLINE_ELEM_TEXT) {
    xmlNodePtr n = xmlNewChild (parent, NULL, BAD_CAST "text", NULL);
    xmlSetProp (n, BAD_CAST "id", BAD_CAST el->id);
    xml_set_fmt (n, "x", el->data.text.x);
    xml_set_fmt (n, "y", el->data.text.y);
    xmlSetProp (n, BAD_CAST "font-family", BAD_CAST (el->data.text.font_family ? el->data.text.font_family : "Cantarell"));
    xml_set_fmt (n, "font-size", el->data.text.font_size);
    if (el->data.text.bold) xmlSetProp (n, BAD_CAST "font-weight", BAD_CAST "bold");
    if (el->data.text.italic) xmlSetProp (n, BAD_CAST "font-style", BAD_CAST "italic");
    if (el->data.text.align != SPLINE_TEXT_LEFT)
      xmlSetProp (n, BAD_CAST "text-anchor",
                  BAD_CAST (el->data.text.align == SPLINE_TEXT_CENTER ? "middle" : "end"));
    g_auto (GStrv) lines = g_strsplit (el->data.text.text ? el->data.text.text : "", "\n", -1);
    if (g_strv_length (lines) <= 1) {
      xmlNodeSetContent (n, BAD_CAST (el->data.text.text ? el->data.text.text : ""));
    } else {
      for (guint i = 0; lines[i]; i++) {
        xmlNodePtr ts = xmlNewTextChild (n, NULL, BAD_CAST "tspan", BAD_CAST lines[i]);
        xml_set_fmt (ts, "x", el->data.text.x);
        if (i > 0) xml_set_fmt (ts, "dy", el->data.text.font_size * 1.25);
      }
    }
    apply_style_xml (n, defs, grad_counter, el);
  } else if (el->type == SPLINE_ELEM_GROUP) {
    xmlNodePtr n = xmlNewChild (parent, NULL, BAD_CAST "g", NULL);
    xmlSetProp (n, BAD_CAST "id", BAD_CAST el->id);
    if (el->name && *el->name) xmlSetProp (n, BAD_CAST "data-name", BAD_CAST el->name);
    if (!el->visible) xmlSetProp (n, BAD_CAST "visibility", BAD_CAST "hidden");
    if (el->locked) xmlSetProp (n, BAD_CAST "data-locked", BAD_CAST "true");
    SplineTransform tf = spline_element_get_transform (el);
    if (!spline_transform_is_identity (tf)) {
      g_autofree char *tfs = spline_transform_to_svg (tf);
      xmlSetProp (n, BAD_CAST "transform", BAD_CAST tfs);
    }
    for (guint i = 0; i < el->data.group.children->len; i++)
      emit_element_xml (n, defs, grad_counter, g_ptr_array_index (el->data.group.children, i));
  }
}

char *
spline_io_export_svg (const SplineDocument *doc)
{
  xmlDocPtr xdoc = xmlNewDoc (BAD_CAST "1.0");
  xmlNodePtr root = xmlNewNode (NULL, BAD_CAST "svg");
  xmlNewNs (root, BAD_CAST "http://www.w3.org/2000/svg", NULL);
  xmlDocSetRootElement (xdoc, root);

  xmlSetProp (root, BAD_CAST "version", BAD_CAST "1.1");
  xml_set_fmt (root, "width", doc->width);
  xml_set_fmt (root, "height", doc->height);
  g_autofree char *fw = fmt_num (doc->width);
  g_autofree char *fh = fmt_num (doc->height);
  g_autofree char *vb = g_strdup_printf ("0 0 %s %s", fw, fh);
  xmlSetProp (root, BAD_CAST "viewBox", BAD_CAST vb);
  xmlSetProp (root, BAD_CAST "data-spline-bg", BAD_CAST (doc->background ? doc->background : "transparent"));

  xmlNodePtr defs = xmlNewChild (root, NULL, BAD_CAST "defs", NULL);
  int grad_counter = 0;

  if (doc->background && g_strcmp0 (doc->background, "transparent") != 0) {
    xmlNodePtr bg = xmlNewChild (root, NULL, BAD_CAST "rect", NULL);
    xmlSetProp (bg, BAD_CAST "id", BAD_CAST "spline-background");
    xmlSetProp (bg, BAD_CAST "x", BAD_CAST "0");
    xmlSetProp (bg, BAD_CAST "y", BAD_CAST "0");
    xmlSetProp (bg, BAD_CAST "width", BAD_CAST fw);
    xmlSetProp (bg, BAD_CAST "height", BAD_CAST fh);
    xmlSetProp (bg, BAD_CAST "fill", BAD_CAST doc->background);
  }

  for (guint li = 0; li < doc->layers->len; li++) {
    const SplineLayer *lyr = g_ptr_array_index (doc->layers, li);
    xmlNodePtr g = xmlNewChild (root, NULL, BAD_CAST "g", NULL);
    xmlSetProp (g, BAD_CAST "id", BAD_CAST lyr->id);
    xmlSetProp (g, BAD_CAST "data-spline-layer", BAD_CAST "true");
    xmlSetProp (g, BAD_CAST "data-name", BAD_CAST lyr->name);
    if (!lyr->visible) xmlSetProp (g, BAD_CAST "visibility", BAD_CAST "hidden");
    if (lyr->locked) xmlSetProp (g, BAD_CAST "data-locked", BAD_CAST "true");
    for (guint ei = 0; ei < lyr->children->len; ei++)
      emit_element_xml (g, defs, &grad_counter, g_ptr_array_index (lyr->children, ei));
  }

  if (!defs->children) {
    xmlUnlinkNode (defs);
    xmlFreeNode (defs);
  }

  xmlChar *mem = NULL;
  int size = 0;
  xmlDocDumpFormatMemoryEnc (xdoc, &mem, &size, "UTF-8", 1);
  char *out = g_strdup ((const char *) mem);
  xmlFree (mem);
  xmlFreeDoc (xdoc);
  return out;
}

/* ============================================================================
 * Import SVG (libxml2)
 * ============================================================================ */

static double
parse_len (const char *val, double def)
{
  if (!val || !*val) return def;
  while (*val && g_ascii_isspace (*val)) val++;
  if (strchr (val, '%')) return def;
  char *end = NULL;
  double v = g_ascii_strtod (val, &end);
  if (end == val) return def;
  if (g_str_has_prefix (end, "pt")) v *= 96.0 / 72.0;
  else if (g_str_has_prefix (end, "mm")) v *= 96.0 / 25.4;
  else if (g_str_has_prefix (end, "cm")) v *= 96.0 / 2.54;
  else if (g_str_has_prefix (end, "in")) v *= 96.0;
  return v;
}

static char *
get_prop_dup (xmlNodePtr n, const char *attr)
{
  xmlChar *v = xmlGetProp (n, BAD_CAST attr);
  if (!v) return NULL;
  char *out = g_strdup ((const char *) v);
  xmlFree (v);
  return out;
}

typedef struct {
  gboolean is_radial;
  SplineLinearGrad linear;
  SplineRadialGrad radial;
} ParsedGrad;

static void
parsed_grad_free (gpointer ptr)
{
  ParsedGrad *pg = ptr;
  if (!pg) return;
  g_clear_pointer (&pg->linear.stops, g_array_unref);
  g_clear_pointer (&pg->radial.stops, g_array_unref);
  g_free (pg);
}

static void
parse_style_into_table (const char *style_str, GHashTable *tbl)
{
  if (!style_str) return;
  g_auto (GStrv) parts = g_strsplit (style_str, ";", -1);
  for (int i = 0; parts[i]; i++) {
    char *colon = strchr (parts[i], ':');
    if (!colon) continue;
    *colon = '\0';
    g_autofree char *k = g_strstrip (g_ascii_strdown (parts[i], -1));
    g_autofree char *v = g_strstrip (g_strdup (colon + 1));
    if (*k) g_hash_table_insert (tbl, g_strdup (k), g_strdup (v));
  }
}

static void
collect_defs_recursive (xmlNodePtr node, GHashTable *grads, GHashTable *markers)
{
  for (xmlNodePtr ch = node->children; ch; ch = ch->next) {
    if (ch->type != XML_ELEMENT_NODE) continue;
    const char *tag = (const char *) ch->name;
    g_autofree char *id = get_prop_dup (ch, "id");
    if (id && (g_strcmp0 (tag, "linearGradient") == 0 || g_strcmp0 (tag, "radialGradient") == 0)) {
      ParsedGrad *pg = g_new0 (ParsedGrad, 1);
      pg->is_radial = (g_strcmp0 (tag, "radialGradient") == 0);
      GArray *stops = g_array_new (FALSE, FALSE, sizeof (SplineGradStop));
      for (xmlNodePtr sn = ch->children; sn; sn = sn->next) {
        if (sn->type != XML_ELEMENT_NODE || g_strcmp0 ((const char *) sn->name, "stop") != 0) continue;
        g_autoptr (GHashTable) st = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
        g_autofree char *st_attr = get_prop_dup (sn, "style");
        parse_style_into_table (st_attr, st);
        g_autofree char *off_s = get_prop_dup (sn, "offset");
        double off = 0.0;
        if (off_s) {
          off = g_ascii_strtod (off_s, NULL);
          if (strchr (off_s, '%')) off /= 100.0;
        }
        g_autofree char *sc_attr = get_prop_dup (sn, "stop-color");
        const char *sc = g_hash_table_lookup (st, "stop-color");
        if (!sc) sc = sc_attr ? sc_attr : "#000000";
        g_autofree char *so_attr = get_prop_dup (sn, "stop-opacity");
        const char *so_s = g_hash_table_lookup (st, "stop-opacity");
        if (!so_s) so_s = so_attr;
        double so = so_s ? g_ascii_strtod (so_s, NULL) : 1.0;
        SplineColor col = { 0, 0, 0, 1 };
        spline_color_from_svg (sc, &col);
        col.a *= CLAMP (so, 0.0, 1.0);
        SplineGradStop stop = { CLAMP (off, 0.0, 1.0), col };
        g_array_append_val (stops, stop);
      }
      if (stops->len == 0) {
        SplineGradStop a = { 0.0, spline_color_from_hex ("#3584e4") };
        SplineGradStop b = { 1.0, spline_color_from_hex ("#9141ac") };
        g_array_append_val (stops, a);
        g_array_append_val (stops, b);
      }
      if (!pg->is_radial) {
        g_autofree char *ang_s = get_prop_dup (ch, "data-angle");
        if (ang_s) {
          pg->linear.angle = g_ascii_strtod (ang_s, NULL);
        } else {
          g_autofree char *sx1 = get_prop_dup (ch, "x1");
          g_autofree char *sy1 = get_prop_dup (ch, "y1");
          g_autofree char *sx2 = get_prop_dup (ch, "x2");
          g_autofree char *sy2 = get_prop_dup (ch, "y2");
          double x1 = sx1 ? g_ascii_strtod (sx1, NULL) : 0.0;
          double y1 = sy1 ? g_ascii_strtod (sy1, NULL) : 0.0;
          double x2 = sx2 ? g_ascii_strtod (sx2, NULL) : 1.0;
          double y2 = sy2 ? g_ascii_strtod (sy2, NULL) : 0.0;
          pg->linear.angle = atan2 (y2 - y1, x2 - x1) * (180.0 / M_PI);
        }
        pg->linear.stops = stops;
        pg->radial.stops = g_array_new (FALSE, FALSE, sizeof (SplineGradStop));
      } else {
        g_autofree char *scx = get_prop_dup (ch, "cx");
        g_autofree char *scy = get_prop_dup (ch, "cy");
        g_autofree char *sr = get_prop_dup (ch, "r");
        double cx = scx ? g_ascii_strtod (scx, NULL) : 0.5;
        double cy = scy ? g_ascii_strtod (scy, NULL) : 0.5;
        double r = sr ? g_ascii_strtod (sr, NULL) : 0.5;
        if (cx > 1.0 || cy > 1.0 || r > 1.0) { cx /= 100.0; cy /= 100.0; r /= 100.0; }
        pg->radial.cx = cx; pg->radial.cy = cy; pg->radial.r = r;
        pg->radial.stops = stops;
        pg->linear.stops = g_array_new (FALSE, FALSE, sizeof (SplineGradStop));
      }
      g_hash_table_insert (grads, g_strdup (id), pg);
    } else if (id && g_strcmp0 (tag, "marker") == 0) {
      SplineMarkerType mt = SPLINE_MARKER_ARROW;
      if (strstr (id, "dot")) mt = SPLINE_MARKER_DOT;
      else if (strstr (id, "diamond")) mt = SPLINE_MARKER_DIAMOND;
      g_hash_table_insert (markers, g_strdup (id), GINT_TO_POINTER (mt));
    } else if (g_strcmp0 (tag, "defs") == 0) {
      collect_defs_recursive (ch, grads, markers);
    }
  }
}

static SplineMarkerType
resolve_marker_url (const char *val, GHashTable *markers)
{
  if (!val || !g_str_has_prefix (val, "url(#")) return SPLINE_MARKER_NONE;
  const char *s = val + 5;
  const char *e = strchr (s, ')');
  if (!e) return SPLINE_MARKER_NONE;
  g_autofree char *id = g_strndup (s, (gsize) (e - s));
  if (g_hash_table_contains (markers, id))
    return (SplineMarkerType) GPOINTER_TO_INT (g_hash_table_lookup (markers, id));
  return SPLINE_MARKER_ARROW;
}

static GHashTable *
merge_style_props (xmlNodePtr node, GHashTable *inherited)
{
  GHashTable *tbl = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
  if (inherited) {
    GHashTableIter it;
    gpointer k, v;
    g_hash_table_iter_init (&it, inherited);
    while (g_hash_table_iter_next (&it, &k, &v))
      g_hash_table_insert (tbl, g_strdup (k), g_strdup (v));
  }
  static const char *attrs[] = {
    "fill", "fill-opacity", "stroke", "stroke-width", "stroke-opacity",
    "stroke-linecap", "stroke-linejoin", "stroke-dasharray", "opacity",
    "marker-start", "marker-end", "font-family", "font-size",
    "font-weight", "font-style", "text-anchor"
  };
  for (guint i = 0; i < G_N_ELEMENTS (attrs); i++) {
    char *v = get_prop_dup (node, attrs[i]);
    if (v) g_hash_table_insert (tbl, g_strdup (attrs[i]), v);
  }
  g_autofree char *st_attr = get_prop_dup (node, "style");
  parse_style_into_table (st_attr, tbl);
  return tbl;
}

static void
apply_parsed_style (GHashTable *tbl, GHashTable *grads, GHashTable *markers, SplineStyle *out)
{
  spline_style_init_default (out);
  const char *fill_raw = g_hash_table_lookup (tbl, "fill");
  if (!fill_raw) fill_raw = "#000000";
  if (g_strcmp0 (fill_raw, "none") == 0) {
    out->fill.kind = SPLINE_FILL_NONE;
  } else if (g_str_has_prefix (fill_raw, "url(#")) {
    const char *s = fill_raw + 5;
    const char *e = strchr (s, ')');
    g_autofree char *gid = e ? g_strndup (s, (gsize) (e - s)) : g_strdup (s);
    ParsedGrad *pg = g_hash_table_lookup (grads, gid);
    if (pg) {
      if (!pg->is_radial) {
        out->fill.kind = SPLINE_FILL_LINEAR;
        out->fill.linear.angle = pg->linear.angle;
        g_array_set_size (out->fill.linear.stops, 0);
        g_array_append_vals (out->fill.linear.stops, pg->linear.stops->data, pg->linear.stops->len);
      } else {
        out->fill.kind = SPLINE_FILL_RADIAL;
        out->fill.radial.cx = pg->radial.cx;
        out->fill.radial.cy = pg->radial.cy;
        out->fill.radial.r = pg->radial.r;
        g_array_set_size (out->fill.radial.stops, 0);
        g_array_append_vals (out->fill.radial.stops, pg->radial.stops->data, pg->radial.stops->len);
      }
    }
  } else {
    SplineColor c;
    if (spline_color_from_svg (fill_raw, &c)) {
      const char *fo = g_hash_table_lookup (tbl, "fill-opacity");
      if (fo) c.a *= CLAMP (g_ascii_strtod (fo, NULL), 0.0, 1.0);
      out->fill.kind = SPLINE_FILL_SOLID;
      out->fill.color = c;
    }
  }

  const char *stroke_raw = g_hash_table_lookup (tbl, "stroke");
  if (!stroke_raw || g_strcmp0 (stroke_raw, "none") == 0) {
    out->stroke.enabled = FALSE;
  } else {
    SplineColor sc = { 0, 0, 0, 1 };
    spline_color_from_svg (stroke_raw, &sc);
    const char *sw_s = g_hash_table_lookup (tbl, "stroke-width");
    double sw = sw_s ? parse_len (sw_s, 1.0) : 1.0;
    const char *so_s = g_hash_table_lookup (tbl, "stroke-opacity");
    double so = so_s ? g_ascii_strtod (so_s, NULL) : 1.0;
    out->stroke.enabled = (sw > 0.0);
    out->stroke.color = sc;
    out->stroke.width = MAX (0.5, sw);
    out->stroke.opacity = CLAMP (so, 0.0, 1.0);

    const char *cap = g_hash_table_lookup (tbl, "stroke-linecap");
    if (g_strcmp0 (cap, "round") == 0) out->stroke.linecap = SPLINE_CAP_ROUND;
    else if (g_strcmp0 (cap, "square") == 0) out->stroke.linecap = SPLINE_CAP_SQUARE;
    else out->stroke.linecap = SPLINE_CAP_BUTT;

    const char *jn = g_hash_table_lookup (tbl, "stroke-linejoin");
    if (g_strcmp0 (jn, "round") == 0) out->stroke.linejoin = SPLINE_JOIN_ROUND;
    else if (g_strcmp0 (jn, "bevel") == 0) out->stroke.linejoin = SPLINE_JOIN_BEVEL;
    else out->stroke.linejoin = SPLINE_JOIN_MITER;

    const char *dash = g_hash_table_lookup (tbl, "stroke-dasharray");
    if (dash && *dash && g_strcmp0 (dash, "none") != 0) {
      if (g_str_has_prefix (dash, "2")) out->stroke.dash_preset = SPLINE_DASH_DOTTED;
      else if (strchr (dash, ',') && strchr (strchr (dash, ',') + 1, ','))
        out->stroke.dash_preset = SPLINE_DASH_DASH_DOT;
      else out->stroke.dash_preset = SPLINE_DASH_DASHED;
    }

    out->stroke.marker_start = resolve_marker_url (g_hash_table_lookup (tbl, "marker-start"), markers);
    out->stroke.marker_end = resolve_marker_url (g_hash_table_lookup (tbl, "marker-end"), markers);
  }

  const char *op_s = g_hash_table_lookup (tbl, "opacity");
  if (op_s) out->opacity = CLAMP (g_ascii_strtod (op_s, NULL), 0.0, 1.0);
}

static SplineElement *
parse_svg_element (SplineDocument *doc,
                   xmlNodePtr node,
                   GHashTable *inherited,
                   GHashTable *grads,
                   GHashTable *markers)
{
  if (node->type != XML_ELEMENT_NODE) return NULL;
  const char *tag = (const char *) node->name;
  if (g_strcmp0 (tag, "defs") == 0 || g_strcmp0 (tag, "title") == 0 ||
      g_strcmp0 (tag, "desc") == 0 || g_strcmp0 (tag, "metadata") == 0)
    return NULL;

  g_autofree char *eid_prop = get_prop_dup (node, "id");
  if (g_strcmp0 (eid_prop, "spline-background") == 0) {
    g_autofree char *bg = get_prop_dup (node, "fill");
    if (bg) { g_free (doc->background); doc->background = g_strdup (bg); }
    return NULL;
  }

  g_autoptr (GHashTable) tbl = merge_style_props (node, inherited);
  g_autofree char *eid = eid_prop ? g_strdup (eid_prop) : spline_document_next_id (doc, tag);
  g_autofree char *dname = get_prop_dup (node, "data-name");
  g_autofree char *vis_s = get_prop_dup (node, "visibility");
  g_autofree char *disp_s = get_prop_dup (node, "display");
  g_autofree char *lock_s = get_prop_dup (node, "data-locked");
  g_autofree char *tf_s = get_prop_dup (node, "transform");

  gboolean visible = g_strcmp0 (vis_s, "hidden") != 0 && g_strcmp0 (disp_s, "none") != 0;
  gboolean locked = g_strcmp0 (lock_s, "true") == 0;
  SplineTransform tf = spline_transform_from_svg (tf_s);
  gboolean has_tf = !spline_transform_is_identity (tf);

  SplineElement *el = NULL;
  if (g_strcmp0 (tag, "rect") == 0) {
    el = spline_element_new (SPLINE_ELEM_RECT, eid);
    g_autofree char *sx = get_prop_dup (node, "x");
    g_autofree char *sy = get_prop_dup (node, "y");
    g_autofree char *sw = get_prop_dup (node, "width");
    g_autofree char *sh = get_prop_dup (node, "height");
    g_autofree char *srx = get_prop_dup (node, "rx");
    g_autofree char *sry = get_prop_dup (node, "ry");
    el->data.rect.x = parse_len (sx, 0.0);
    el->data.rect.y = parse_len (sy, 0.0);
    el->data.rect.width = MAX (1.0, parse_len (sw, 0.0));
    el->data.rect.height = MAX (1.0, parse_len (sh, 0.0));
    el->data.rect.rx = parse_len (srx, 0.0);
    el->data.rect.ry = parse_len (sry, 0.0);
  } else if (g_strcmp0 (tag, "circle") == 0) {
    el = spline_element_new (SPLINE_ELEM_ELLIPSE, eid);
    g_autofree char *scx = get_prop_dup (node, "cx");
    g_autofree char *scy = get_prop_dup (node, "cy");
    g_autofree char *sr = get_prop_dup (node, "r");
    el->data.ellipse.cx = parse_len (scx, 0.0);
    el->data.ellipse.cy = parse_len (scy, 0.0);
    el->data.ellipse.rx = el->data.ellipse.ry = parse_len (sr, 0.0);
  } else if (g_strcmp0 (tag, "ellipse") == 0) {
    el = spline_element_new (SPLINE_ELEM_ELLIPSE, eid);
    g_autofree char *scx = get_prop_dup (node, "cx");
    g_autofree char *scy = get_prop_dup (node, "cy");
    g_autofree char *srx = get_prop_dup (node, "rx");
    g_autofree char *sry = get_prop_dup (node, "ry");
    el->data.ellipse.cx = parse_len (scx, 0.0);
    el->data.ellipse.cy = parse_len (scy, 0.0);
    el->data.ellipse.rx = parse_len (srx, 0.0);
    el->data.ellipse.ry = parse_len (sry, 0.0);
  } else if (g_strcmp0 (tag, "line") == 0) {
    el = spline_element_new (SPLINE_ELEM_LINE, eid);
    g_autofree char *sx1 = get_prop_dup (node, "x1");
    g_autofree char *sy1 = get_prop_dup (node, "y1");
    g_autofree char *sx2 = get_prop_dup (node, "x2");
    g_autofree char *sy2 = get_prop_dup (node, "y2");
    el->data.line.x1 = parse_len (sx1, 0.0);
    el->data.line.y1 = parse_len (sy1, 0.0);
    el->data.line.x2 = parse_len (sx2, 0.0);
    el->data.line.y2 = parse_len (sy2, 0.0);
  } else if (g_strcmp0 (tag, "polygon") == 0 || g_strcmp0 (tag, "polyline") == 0) {
    g_autofree char *pts_str = get_prop_dup (node, "points");
    g_autoptr (GArray) pts = g_array_new (FALSE, FALSE, sizeof (SplinePoint));
    if (pts_str) {
      const char *pp = pts_str;
      while (has_next_num (pp)) {
        double px = read_next_num (&pp);
        if (!has_next_num (pp)) break;
        double py = read_next_num (&pp);
        SplinePoint pt = { px, py };
        g_array_append_val (pts, pt);
      }
    }
    g_autofree char *sides_s = get_prop_dup (node, "data-poly-sides");
    if (sides_s && pts->len >= 3) {
      el = spline_element_new (SPLINE_ELEM_POLYGON, eid);
      g_autofree char *star_s = get_prop_dup (node, "data-poly-star");
      g_autofree char *inner_s = get_prop_dup (node, "data-poly-inner");
      el->data.poly.sides = MAX (3, atoi (sides_s));
      el->data.poly.is_star = g_strcmp0 (star_s, "true") == 0;
      el->data.poly.inner_ratio = inner_s ? g_ascii_strtod (inner_s, NULL) : 0.45;
      SplinePoint p0 = g_array_index (pts, SplinePoint, 0);
      double minx = p0.x, maxx = p0.x, miny = p0.y, maxy = p0.y;
      for (guint i = 1; i < pts->len; i++) {
        SplinePoint pt = g_array_index (pts, SplinePoint, i);
        minx = MIN (minx, pt.x); maxx = MAX (maxx, pt.x);
        miny = MIN (miny, pt.y); maxy = MAX (maxy, pt.y);
      }
      double cx = (minx + maxx) * 0.5, cy = (miny + maxy) * 0.5;
      double rx = 0.0, ry = 0.0;
      guint step = el->data.poly.is_star ? 2 : 1;
      for (guint i = 0; i < pts->len; i += step) {
        SplinePoint pt = g_array_index (pts, SplinePoint, i);
        rx = MAX (rx, fabs (pt.x - cx));
        ry = MAX (ry, fabs (pt.y - cy));
      }
      el->data.poly.cx = cx; el->data.poly.cy = cy;
      el->data.poly.rx = MAX (1.0, rx > 0 ? rx : (maxx - minx) * 0.5);
      el->data.poly.ry = MAX (1.0, ry > 0 ? ry : (maxy - miny) * 0.5);
    } else {
      el = spline_element_new (SPLINE_ELEM_PATH, eid);
      SplineSubPath *sp = spline_subpath_new (g_strcmp0 (tag, "polygon") == 0);
      for (guint i = 0; i < pts->len; i++) {
        SplinePoint pt = g_array_index (pts, SplinePoint, i);
        SplinePathNode nd = { .x = pt.x, .y = pt.y };
        g_array_append_val (sp->nodes, nd);
      }
      g_ptr_array_add (el->data.path.subpaths, sp);
    }
  } else if (g_strcmp0 (tag, "path") == 0) {
    el = spline_element_new (SPLINE_ELEM_PATH, eid);
    g_ptr_array_unref (el->data.path.subpaths);
    g_autofree char *d = get_prop_dup (node, "d");
    el->data.path.subpaths = spline_io_parse_path_d (d);
  } else if (g_strcmp0 (tag, "text") == 0) {
    el = spline_element_new (SPLINE_ELEM_TEXT, eid);
    g_autofree char *sx = get_prop_dup (node, "x");
    g_autofree char *sy = get_prop_dup (node, "y");
    el->data.text.x = parse_len (sx, 0.0);
    el->data.text.y = parse_len (sy, 28.0);
    GString *txt = g_string_new ("");
    for (xmlNodePtr ch = node->children; ch; ch = ch->next) {
      if (ch->type == XML_TEXT_NODE && ch->content) {
        g_autofree char *t = g_strstrip (g_strdup ((const char *) ch->content));
        if (*t) { if (txt->len > 0) g_string_append_c (txt, '\n'); g_string_append (txt, t); }
      } else if (ch->type == XML_ELEMENT_NODE && g_strcmp0 ((const char *) ch->name, "tspan") == 0) {
        xmlChar *c = xmlNodeGetContent (ch);
        if (txt->len > 0) g_string_append_c (txt, '\n');
        if (c) { g_string_append (txt, (const char *) c); xmlFree (c); }
      }
    }
    g_free (el->data.text.text);
    el->data.text.text = g_string_free (txt, FALSE);
    const char *ff = g_hash_table_lookup (tbl, "font-family");
    if (ff) {
      g_free (el->data.text.font_family);
      el->data.text.font_family = g_strdup (ff);
    }
    const char *fs = g_hash_table_lookup (tbl, "font-size");
    if (fs) el->data.text.font_size = MAX (6.0, parse_len (fs, 28.0));
    const char *fw = g_hash_table_lookup (tbl, "font-weight");
    el->data.text.bold = (fw && (g_ascii_strcasecmp (fw, "bold") == 0 || atoi (fw) >= 700));
    const char *fst = g_hash_table_lookup (tbl, "font-style");
    el->data.text.italic = (fst && g_ascii_strcasecmp (fst, "italic") == 0);
    const char *anc = g_hash_table_lookup (tbl, "text-anchor");
    el->data.text.align = (g_strcmp0 (anc, "middle") == 0) ? SPLINE_TEXT_CENTER :
                          (g_strcmp0 (anc, "end") == 0)    ? SPLINE_TEXT_RIGHT :
                                                             SPLINE_TEXT_LEFT;
  } else if (g_strcmp0 (tag, "g") == 0) {
    el = spline_element_new (SPLINE_ELEM_GROUP, eid);
    for (xmlNodePtr ch = node->children; ch; ch = ch->next) {
      SplineElement *child = parse_svg_element (doc, ch, tbl, grads, markers);
      if (child) g_ptr_array_add (el->data.group.children, child);
    }
  }

  if (!el) return NULL;
  g_free (el->name);
  el->name = g_strdup (dname ? dname : eid);
  el->visible = visible;
  el->locked = locked;
  el->has_extra_transform = has_tf;
  el->extra_transform = tf;
  spline_style_clear (&el->style);
  apply_parsed_style (tbl, grads, markers, &el->style);
  return el;
}

SplineDocument *
spline_io_import_svg_text (const char *xml, gsize len, GError **error)
{
  if (!xml || len == 0) {
    g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Empty SVG data");
    return NULL;
  }
  xmlDocPtr xdoc = xmlReadMemory (xml, (int) len, "document.svg", NULL, XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
  if (!xdoc) {
    g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Failed to parse SVG XML");
    return NULL;
  }
  xmlNodePtr root = xmlDocGetRootElement (xdoc);
  if (!root || g_strcmp0 ((const char *) root->name, "svg") != 0) {
    xmlFreeDoc (xdoc);
    g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Root element is not <svg>");
    return NULL;
  }

  double vb_w = 800.0, vb_h = 600.0;
  g_autofree char *vb = get_prop_dup (root, "viewBox");
  if (vb) {
    const char *vp = vb;
    if (has_next_num (vp)) (void) read_next_num (&vp);
    if (has_next_num (vp)) (void) read_next_num (&vp);
    if (has_next_num (vp)) vb_w = read_next_num (&vp);
    if (has_next_num (vp)) vb_h = read_next_num (&vp);
  }
  g_autofree char *sw = get_prop_dup (root, "width");
  g_autofree char *sh = get_prop_dup (root, "height");
  double w = parse_len (sw, vb_w);
  double h = parse_len (sh, vb_h);
  if (w <= 0) w = 800.0;
  if (h <= 0) h = 600.0;

  g_autofree char *bg = get_prop_dup (root, "data-spline-bg");
  SplineDocument *doc = spline_document_new (w, h, bg ? bg : "transparent");
  g_ptr_array_set_size (doc->layers, 0);

  g_autoptr (GHashTable) grads = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, parsed_grad_free);
  g_autoptr (GHashTable) markers = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  collect_defs_recursive (root, grads, markers);

  SplineLayer *def_layer = spline_layer_new ("layer-1", "Layer 1");
  for (xmlNodePtr ch = root->children; ch; ch = ch->next) {
    if (ch->type != XML_ELEMENT_NODE) continue;
    g_autofree char *is_layer = get_prop_dup (ch, "data-spline-layer");
    if (g_strcmp0 ((const char *) ch->name, "g") == 0 && g_strcmp0 (is_layer, "true") == 0) {
      g_autofree char *lid = get_prop_dup (ch, "id");
      g_autofree char *lname = get_prop_dup (ch, "data-name");
      g_autofree char *vis = get_prop_dup (ch, "visibility");
      g_autofree char *lck = get_prop_dup (ch, "data-locked");
      SplineLayer *lyr = spline_layer_new (lid ? lid : "layer", lname ? lname : "Layer");
      lyr->visible = g_strcmp0 (vis, "hidden") != 0;
      lyr->locked = g_strcmp0 (lck, "true") == 0;
      for (xmlNodePtr gc = ch->children; gc; gc = gc->next) {
        SplineElement *el = parse_svg_element (doc, gc, NULL, grads, markers);
        if (el) g_ptr_array_add (lyr->children, el);
      }
      g_ptr_array_add (doc->layers, lyr);
    } else {
      SplineElement *el = parse_svg_element (doc, ch, NULL, grads, markers);
      if (el) g_ptr_array_add (def_layer->children, el);
    }
  }

  if (def_layer->children->len > 0 || doc->layers->len == 0)
    g_ptr_array_insert (doc->layers, 0, def_layer);
  else
    spline_layer_free (def_layer);

  SplineLayer *first = g_ptr_array_index (doc->layers, 0);
  g_free (doc->active_layer_id);
  doc->active_layer_id = g_strdup (first->id);
  doc->modified = FALSE;

  xmlFreeDoc (xdoc);
  return doc;
}

SplineDocument *
spline_io_import_svg_file (GFile *file, GError **error)
{
  g_autofree char *contents = NULL;
  gsize len = 0;
  if (!g_file_load_contents (file, NULL, &contents, &len, NULL, error))
    return NULL;
  SplineDocument *doc = spline_io_import_svg_text (contents, len, error);
  if (doc) {
    spline_document_set_file (doc, file);
    doc->modified = FALSE;
  }
  return doc;
}

gboolean
spline_io_save_svg_file (const SplineDocument *doc, GFile *file, GError **error)
{
  g_autofree char *xml = spline_io_export_svg (doc);
  return g_file_replace_contents (file, xml, strlen (xml), NULL, FALSE,
                                  G_FILE_CREATE_NONE, NULL, NULL, error);
}

gboolean
spline_io_export_png (const SplineDocument *doc,
                      const char *path,
                      double scale,
                      const char *bg_override,
                      GError **error)
{
  int px_w = MAX (1, (int) lround (doc->width * scale));
  int px_h = MAX (1, (int) lround (doc->height * scale));
  cairo_surface_t *surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, px_w, px_h);
  cairo_t *cr = cairo_create (surf);
  cairo_scale (cr, scale, scale);
  spline_renderer_draw_document (cr, doc, bg_override);
  cairo_destroy (cr);

  cairo_status_t st = cairo_surface_write_to_png (surf, path);
  cairo_surface_destroy (surf);
  if (st != CAIRO_STATUS_SUCCESS) {
    g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                 "PNG export failed: %s", cairo_status_to_string (st));
    return FALSE;
  }
  return TRUE;
}
