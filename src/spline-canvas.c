#include "spline-canvas.h"

#include <math.h>
#include "spline-geometry.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const SplineToolSpec TOOL_SPECS[SPLINE_TOOL_COUNT] = {
  { SPLINE_TOOL_SELECT,       "Select",          "tool-select-symbolic",       "V", "Click to select, drag to move or resize (Shift constrains)" },
  { SPLINE_TOOL_NODE,         "Edit Nodes",      "tool-node-symbolic",         "A", "Drag anchors or Bezier handles; double-click curve to add node" },
  { SPLINE_TOOL_RECT,         "Rectangle",       "tool-rect-symbolic",         "R", "Drag to draw rectangle (Shift = square, Alt = from center)" },
  { SPLINE_TOOL_ROUNDED_RECT, "Rounded Rect",    "tool-rounded-rect-symbolic", "U", "Drag to draw rounded rectangle (Shift = square)" },
  { SPLINE_TOOL_ELLIPSE,      "Ellipse",         "tool-ellipse-symbolic",      "O", "Drag to draw ellipse (Shift = circle, Alt = from center)" },
  { SPLINE_TOOL_LINE,         "Line",            "tool-line-symbolic",         "L", "Drag to draw line (Shift snaps to 45°)" },
  { SPLINE_TOOL_POLYLINE,     "Polyline",        "tool-polyline-symbolic",     "Y", "Click to add points (Shift snaps 45°); Enter, double-click, or click first point to finish" },
  { SPLINE_TOOL_POLYGON,      "Polygon",         "tool-polygon-symbolic",      "P", "Drag to draw polygon (adjust sides below)" },
  { SPLINE_TOOL_STAR,         "Star",            "tool-star-symbolic",         "S", "Drag to draw star (adjust points & ratio in Properties)" },
  { SPLINE_TOOL_PEN,          "Pen (Bézier)",    "tool-pen-symbolic",          "B", "Click for corners, drag for curves; Enter or double-click finishes" },
  { SPLINE_TOOL_PENCIL,       "Freehand Pencil", "tool-pencil-symbolic",       "N", "Drag freely to draw smooth vector strokes" },
  { SPLINE_TOOL_TEXT,         "Text",            "tool-text-symbolic",         "T", "Click anywhere on canvas to place and edit text" },
  { SPLINE_TOOL_EYEDROPPER,   "Eyedropper",      "tool-eyedropper-symbolic",   "I", "Click object to sample fill (Shift+click samples stroke)" },
  { SPLINE_TOOL_PAN,          "Pan",             "tool-pan-symbolic",          "H", "Drag to pan canvas (or hold Space / Middle-click anywhere)" },
};

const SplineToolSpec *
spline_canvas_get_tool_specs (int *out_count)
{
  if (out_count) *out_count = SPLINE_TOOL_COUNT;
  return TOOL_SPECS;
}

const SplineToolSpec *
spline_canvas_get_tool_spec (SplineToolId id)
{
  if (id >= 0 && id < SPLINE_TOOL_COUNT)
    return &TOOL_SPECS[id];
  return &TOOL_SPECS[0];
}

enum {
  SIG_DOCUMENT_CHANGED,
  SIG_SELECTION_CHANGED,
  SIG_TOOL_CHANGED,
  SIG_ZOOM_CHANGED,
  SIG_CURSOR_MOVED,
  SIG_STATUS_HINT,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

typedef enum {
  DRAG_NONE = 0,
  DRAG_MOVE,
  DRAG_RESIZE,
  DRAG_ROTATE,
  DRAG_MARQUEE,
  DRAG_CREATE_SHAPE,
  DRAG_NODE_ANCHOR,
  DRAG_NODE_IN,
  DRAG_NODE_OUT,
  DRAG_PEN_HANDLE,
  DRAG_PENCIL,
  DRAG_PAN
} DragMode;

typedef struct {
  char *id;
  SplineRect orig_bbox;
  double orig_rotation;
} SelOrigState;

static void
sel_orig_free (gpointer p)
{
  SelOrigState *s = p;
  if (!s) return;
  g_free (s->id);
  g_free (s);
}

struct _SplineCanvas {
  GtkDrawingArea parent_instance;

  SplineDocument *doc;
  SplineViewport viewport;
  SplineOverlayState *overlay;
  SplineToolId active_tool;
  gboolean fitted_once;

  gboolean space_panning;
  gboolean middle_panning;
  gboolean has_pointer;
  double pointer_sx, pointer_sy;
  double drag_start_sx, drag_start_sy;
  double pan_last_sx, pan_last_sy;
  gboolean pinch_active;
  gboolean pinch_is_touchpad;
  gboolean pinch_zoom_unlocked;
  double pinch_base_zoom;
  double pinch_unlock_scale;
  double pinch_doc_x, pinch_doc_y;
  double pinch_anchor_x, pinch_anchor_y;

  /* Tool creation defaults */
  int default_poly_sides;
  int default_star_points;
  double default_star_inner;
  char *default_font_family;
  double default_font_size;
  gboolean default_text_bold;
  gboolean default_text_italic;
  SplineTextAlign default_text_align;
  gboolean default_text_outline;
  gboolean default_text_fill;

  DragMode drag_mode;
  SplinePoint start_doc;
  int resize_handle; /* 0..7 */
  SplineRect combined_orig;
  double rot_start_angle;
  GPtrArray *sel_origs; /* SelOrigState* */
  gboolean pushed_history;

  SplineElement *creating_el;
  int node_sp_idx, node_idx;
  gboolean node_pushed;

  GtkWidget *context_menu;
  GtkWidget *text_popover;
  GtkWidget *text_entry;
  char *editing_text_id;
};

G_DEFINE_FINAL_TYPE (SplineCanvas, spline_canvas, GTK_TYPE_DRAWING_AREA)

static void
notify_selection (SplineCanvas *self)
{
  g_signal_emit (self, signals[SIG_SELECTION_CHANGED], 0);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
set_badge (SplineCanvas *self, const char *txt, SplinePoint doc_pos)
{
  g_free (self->overlay->badge_text);
  self->overlay->badge_text = g_strdup (txt);
  self->overlay->badge_pos_doc = doc_pos;
}

static void
clear_overlays_transient (SplineCanvas *self)
{
  g_free (self->overlay->badge_text);
  self->overlay->badge_text = NULL;
  g_array_set_size (self->overlay->guides, 0);
  self->overlay->has_marquee = FALSE;
}

static void
clamp_viewport (SplineCanvas *self)
{
  if (!self->doc) return;
  int vw = gtk_widget_get_width (GTK_WIDGET (self));
  int vh = gtk_widget_get_height (GTK_WIDGET (self));
  if (vw <= 20 || vh <= 20) return;

  double art_w = self->doc->width * self->viewport.zoom;
  double art_h = self->doc->height * self->viewport.zoom;
  double margin = 96.0;

  double min_x = (art_w + margin <= vw) ? (-art_w + margin) : (vw - art_w - margin);
  double max_x = (art_w + margin <= vw) ? (vw - margin) : margin;
  if (min_x > max_x) { double t = min_x; min_x = max_x; max_x = t; }
  self->viewport.pan_x = CLAMP (self->viewport.pan_x, min_x, max_x);

  double min_y = (art_h + margin <= vh) ? (-art_h + margin) : (vh - art_h - margin);
  double max_y = (art_h + margin <= vh) ? (vh - margin) : margin;
  if (min_y > max_y) { double t = min_y; min_y = max_y; max_y = t; }
  self->viewport.pan_y = CLAMP (self->viewport.pan_y, min_y, max_y);
}

static void
on_canvas_resize (GtkDrawingArea *area G_GNUC_UNUSED, int w, int h, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  if (w <= 20 || h <= 20 || !self->doc) return;
  if (!self->fitted_once) {
    self->fitted_once = TRUE;
    spline_viewport_fit (&self->viewport, self->doc->width, self->doc->height, (double) w, (double) h, 48.0);
    g_signal_emit (self, signals[SIG_ZOOM_CHANGED], 0, self->viewport.zoom);
  }
  clamp_viewport (self);
}

static void
on_draw (GtkDrawingArea *area G_GNUC_UNUSED,
         cairo_t *cr,
         int width,
         int height,
         gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  if (!self->doc) return;
  if (!self->fitted_once && width > 40 && height > 40) {
    self->fitted_once = TRUE;
    spline_viewport_fit (&self->viewport, self->doc->width, self->doc->height, (double) width, (double) height, 48.0);
    clamp_viewport (self);
    g_signal_emit (self, signals[SIG_ZOOM_CHANGED], 0, self->viewport.zoom);
  }
  gboolean dark = adw_style_manager_get_dark (adw_style_manager_get_default ());
  spline_renderer_draw_workspace (cr, width, height, self->doc, &self->viewport, self->overlay, dark);
}

static int
hit_selection_handle (SplineCanvas *self, double sx, double sy)
{
  SplineRect bb;
  if (!spline_renderer_combined_selection_bbox (self->doc, self->overlay->selection, &bb))
    return -1;
  SplineHandlePos h[9];
  spline_renderer_handle_positions (bb, &self->viewport, h);
  if (hypot (sx - h[8].x, sy - h[8].y) <= 7.5)
    return 8;
  for (int i = 0; i < 8; i++) {
    if (hypot (sx - h[i].x, sy - h[i].y) <= 7.5)
      return i;
  }
  return -1;
}

static SplineRect
compute_drag_box (SplinePoint start, SplinePoint cur, gboolean shift, gboolean alt)
{
  double dx = cur.x - start.x;
  double dy = cur.y - start.y;
  if (shift) {
    double m = MAX (fabs (dx), fabs (dy));
    dx = copysign (m, dx != 0.0 ? dx : 1.0);
    dy = copysign (m, dy != 0.0 ? dy : 1.0);
  }
  if (alt)
    return (SplineRect) { start.x - fabs (dx), start.y - fabs (dy), fabs (dx) * 2.0, fabs (dy) * 2.0 };
  return spline_rect_normalize ((SplineRect) { start.x, start.y, dx, dy });
}

static void
snap_angle_45 (double x0, double y0, double x1, double y1, double *ox, double *oy)
{
  double ang = atan2 (y1 - y0, x1 - x0);
  double len = hypot (x1 - x0, y1 - y0);
  double q = round (ang / (M_PI / 4.0)) * (M_PI / 4.0);
  *ox = x0 + cos (q) * len;
  *oy = y0 + sin (q) * len;
}

static void
commit_pen_path (SplineCanvas *self, gboolean closed)
{
  if (self->overlay->pen_nodes->len >= 2) {
    SplinePathNode a = g_array_index (self->overlay->pen_nodes, SplinePathNode, self->overlay->pen_nodes->len - 2);
    SplinePathNode b = g_array_index (self->overlay->pen_nodes, SplinePathNode, self->overlay->pen_nodes->len - 1);
    if (!a.has_out && !b.has_in && !b.has_out && hypot (b.x - a.x, b.y - a.y) < 1.5 &&
        self->overlay->pen_nodes->len > 2) {
      g_array_set_size (self->overlay->pen_nodes, self->overlay->pen_nodes->len - 1);
    }
    gboolean is_poly = (self->active_tool == SPLINE_TOOL_POLYLINE);
    spline_document_push_undo (self->doc, is_poly ? "Draw Polyline" : "Draw Path", NULL);
    g_autofree char *id = spline_document_next_id (self->doc, is_poly ? "polyline" : "path");
    SplineElement *el = spline_element_new (SPLINE_ELEM_PATH, id);
    spline_style_clear (&el->style);
    spline_style_copy (&self->doc->default_style, &el->style);
    if (!closed) {
      el->style.stroke.enabled = TRUE;
      if (is_poly)
        el->style.fill.kind = SPLINE_FILL_NONE;
    }
    SplineSubPath *sp = spline_subpath_new (closed);
    g_array_append_vals (sp->nodes, self->overlay->pen_nodes->data, self->overlay->pen_nodes->len);
    g_ptr_array_add (el->data.path.subpaths, sp);
    spline_document_add_element (self->doc, el, NULL);
    spline_canvas_select_single (self, el->id);
    spline_canvas_emit_document_changed (self);
  }
  g_array_set_size (self->overlay->pen_nodes, 0);
  self->overlay->has_pen_cursor = FALSE;
  self->overlay->pen_close_hover = FALSE;
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
capture_sel_origs (SplineCanvas *self)
{
  g_ptr_array_set_size (self->sel_origs, 0);
  GHashTableIter it;
  gpointer key;
  g_hash_table_iter_init (&it, self->overlay->selection);
  while (g_hash_table_iter_next (&it, &key, NULL)) {
    const SplineElement *el = spline_document_find_element (self->doc, (const char *) key);
    if (!el) continue;
    SelOrigState *s = g_new0 (SelOrigState, 1);
    s->id = g_strdup (el->id);
    s->orig_bbox = spline_element_local_bbox (el);
    s->orig_rotation = el->rotation;
    g_ptr_array_add (self->sel_origs, s);
  }
}

static gboolean
hit_node_part (SplineCanvas *self, const SplineElement *pel, double sx, double sy,
               DragMode *out_mode, int *out_sp, int *out_idx)
{
  SplineTransform tf = spline_element_get_transform (pel);
  for (guint s = 0; s < pel->data.path.subpaths->len; s++) {
    const SplineSubPath *sp = g_ptr_array_index (pel->data.path.subpaths, s);
    for (guint i = 0; i < sp->nodes->len; i++) {
      SplinePathNode nd = g_array_index (sp->nodes, SplinePathNode, i);
      double dx, dy, hsx, hsy;
      if (nd.has_in) {
        spline_transform_apply (tf, nd.in_x, nd.in_y, &dx, &dy);
        spline_viewport_doc_to_screen (&self->viewport, dx, dy, &hsx, &hsy);
        if (hypot (sx - hsx, sy - hsy) <= 7.0) {
          *out_mode = DRAG_NODE_IN; *out_sp = (int) s; *out_idx = (int) i;
          return TRUE;
        }
      }
      if (nd.has_out) {
        spline_transform_apply (tf, nd.out_x, nd.out_y, &dx, &dy);
        spline_viewport_doc_to_screen (&self->viewport, dx, dy, &hsx, &hsy);
        if (hypot (sx - hsx, sy - hsy) <= 7.0) {
          *out_mode = DRAG_NODE_OUT; *out_sp = (int) s; *out_idx = (int) i;
          return TRUE;
        }
      }
      spline_transform_apply (tf, nd.x, nd.y, &dx, &dy);
      spline_viewport_doc_to_screen (&self->viewport, dx, dy, &hsx, &hsy);
      if (hypot (sx - hsx, sy - hsy) <= 7.5) {
        *out_mode = DRAG_NODE_ANCHOR; *out_sp = (int) s; *out_idx = (int) i;
        return TRUE;
      }
    }
  }
  return FALSE;
}

static void
on_drag_begin (GtkGestureDrag *gesture, double sx, double sy, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  gtk_widget_grab_focus (GTK_WIDGET (self));
  self->drag_start_sx = sx;
  self->drag_start_sy = sy;
  self->pushed_history = FALSE;

  GdkModifierType state = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (gesture));
  gboolean shift = (state & GDK_SHIFT_MASK) != 0;

  if (self->space_panning || self->active_tool == SPLINE_TOOL_PAN) {
    self->drag_mode = DRAG_PAN;
    self->pan_last_sx = sx;
    self->pan_last_sy = sy;
    gtk_widget_set_cursor_from_name (GTK_WIDGET (self), "grabbing");
    return;
  }

  double dx, dy;
  spline_viewport_screen_to_doc (&self->viewport, sx, sy, &dx, &dy);
  self->start_doc = (SplinePoint) { dx, dy };

  if (self->active_tool == SPLINE_TOOL_SELECT) {
    int handle = hit_selection_handle (self, sx, sy);
    if (handle >= 0) {
      spline_renderer_combined_selection_bbox (self->doc, self->overlay->selection, &self->combined_orig);
      capture_sel_origs (self);
      if (handle == 8) {
        self->drag_mode = DRAG_ROTATE;
        self->rot_start_angle = atan2 (dy - (self->combined_orig.y + self->combined_orig.h * 0.5),
                                       dx - (self->combined_orig.x + self->combined_orig.w * 0.5)) * (180.0 / M_PI);
      } else {
        self->drag_mode = DRAG_RESIZE;
        self->resize_handle = handle;
      }
      return;
    }

    double tol = 6.0 / MAX (0.2, self->viewport.zoom);
    SplineElement *hit = spline_document_hit_test (self->doc, dx, dy, tol);
    if (hit) {
      if (shift) {
        if (g_hash_table_contains (self->overlay->selection, hit->id))
          g_hash_table_remove (self->overlay->selection, hit->id);
        else
          g_hash_table_add (self->overlay->selection, g_strdup (hit->id));
        notify_selection (self);
      } else if (!g_hash_table_contains (self->overlay->selection, hit->id)) {
        spline_canvas_select_single (self, hit->id);
      }
      if (g_hash_table_contains (self->overlay->selection, hit->id)) {
        self->drag_mode = DRAG_MOVE;
        spline_renderer_combined_selection_bbox (self->doc, self->overlay->selection, &self->combined_orig);
      }
    } else {
      if (!shift) spline_canvas_clear_selection (self);
      self->drag_mode = DRAG_MARQUEE;
      self->overlay->has_marquee = TRUE;
      self->overlay->marquee_rect = (SplineRect) { dx, dy, 0.0, 0.0 };
      gtk_widget_queue_draw (GTK_WIDGET (self));
    }
  } else if (self->active_tool == SPLINE_TOOL_NODE) {
    self->node_pushed = FALSE;
    const SplineElement *pel = self->overlay->editing_path_id
                                   ? spline_document_find_element (self->doc, self->overlay->editing_path_id)
                                   : NULL;
    DragMode nm = DRAG_NONE;
    int sp_i = -1, n_i = -1;
    if (pel && pel->type == SPLINE_ELEM_PATH && hit_node_part (self, pel, sx, sy, &nm, &sp_i, &n_i)) {
      self->drag_mode = nm;
      self->node_sp_idx = sp_i;
      self->node_idx = n_i;
      if (nm == DRAG_NODE_ANCHOR) {
        self->overlay->selected_sp_idx = sp_i;
        self->overlay->selected_node_idx = n_i;
      }
      gtk_widget_queue_draw (GTK_WIDGET (self));
      return;
    }
    SplineElement *hit = spline_document_hit_test (self->doc, dx, dy, 6.0 / MAX (0.2, self->viewport.zoom));
    if (hit && hit->type == SPLINE_ELEM_PATH) {
      g_free (self->overlay->editing_path_id);
      self->overlay->editing_path_id = g_strdup (hit->id);
      self->overlay->selected_sp_idx = -1;
      self->overlay->selected_node_idx = -1;
      spline_canvas_select_single (self, hit->id);
    }
    self->drag_mode = DRAG_NONE;
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->active_tool == SPLINE_TOOL_POLYLINE) {
    if (self->overlay->pen_nodes->len >= 3) {
      SplinePathNode f = g_array_index (self->overlay->pen_nodes, SplinePathNode, 0);
      double fx, fy;
      spline_viewport_doc_to_screen (&self->viewport, f.x, f.y, &fx, &fy);
      if (hypot (sx - fx, sy - fy) <= 10.0) {
        commit_pen_path (self, TRUE);
        return;
      }
    }
    double px, py;
    spline_document_snap_point (self->doc, dx, dy, NULL, &px, &py, NULL);
    if (shift && self->overlay->pen_nodes->len > 0) {
      SplinePathNode last = g_array_index (self->overlay->pen_nodes, SplinePathNode,
                                           self->overlay->pen_nodes->len - 1);
      snap_angle_45 (last.x, last.y, px, py, &px, &py);
    }
    gboolean append = TRUE;
    if (self->overlay->pen_nodes->len > 0) {
      SplinePathNode last = g_array_index (self->overlay->pen_nodes, SplinePathNode,
                                           self->overlay->pen_nodes->len - 1);
      if (hypot (px - last.x, py - last.y) < 1.5)
        append = FALSE;
    }
    if (append) {
      SplinePathNode nd = { .x = px, .y = py };
      g_array_append_val (self->overlay->pen_nodes, nd);
    }
    self->drag_mode = DRAG_NONE;
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->active_tool >= SPLINE_TOOL_RECT && self->active_tool <= SPLINE_TOOL_STAR) {
    double sxp, syp;
    spline_document_snap_point (self->doc, dx, dy, NULL, &sxp, &syp, NULL);
    self->start_doc = (SplinePoint) { sxp, syp };
    spline_document_push_undo (self->doc, "Draw Shape", NULL);
    SplineElement *el = NULL;
    if (self->active_tool == SPLINE_TOOL_RECT || self->active_tool == SPLINE_TOOL_ROUNDED_RECT) {
      g_autofree char *id = spline_document_next_id (self->doc, "rect");
      el = spline_element_new (SPLINE_ELEM_RECT, id);
      el->data.rect.x = sxp; el->data.rect.y = syp;
      el->data.rect.width = 1.0; el->data.rect.height = 1.0;
      if (self->active_tool == SPLINE_TOOL_ROUNDED_RECT)
        el->data.rect.rx = el->data.rect.ry = 14.0;
    } else if (self->active_tool == SPLINE_TOOL_ELLIPSE) {
      g_autofree char *id = spline_document_next_id (self->doc, "ellipse");
      el = spline_element_new (SPLINE_ELEM_ELLIPSE, id);
      el->data.ellipse.cx = sxp; el->data.ellipse.cy = syp;
      el->data.ellipse.rx = 1.0; el->data.ellipse.ry = 1.0;
    } else if (self->active_tool == SPLINE_TOOL_LINE) {
      g_autofree char *id = spline_document_next_id (self->doc, "line");
      el = spline_element_new (SPLINE_ELEM_LINE, id);
      el->data.line.x1 = sxp; el->data.line.y1 = syp;
      el->data.line.x2 = sxp + 1.0; el->data.line.y2 = syp;
    } else {
      g_autofree char *id = spline_document_next_id (self->doc, "poly");
      el = spline_element_new (SPLINE_ELEM_POLYGON, id);
      el->data.poly.cx = sxp; el->data.poly.cy = syp;
      el->data.poly.rx = 1.0; el->data.poly.ry = 1.0;
      el->data.poly.is_star = (self->active_tool == SPLINE_TOOL_STAR);
      el->data.poly.sides = el->data.poly.is_star ? self->default_star_points : self->default_poly_sides;
      el->data.poly.inner_ratio = self->default_star_inner;
    }
    spline_style_clear (&el->style);
    spline_style_copy (&self->doc->default_style, &el->style);
    if (self->active_tool == SPLINE_TOOL_LINE) {
      el->style.fill.kind = SPLINE_FILL_NONE;
      el->style.stroke.enabled = TRUE;
    }
    spline_document_add_element (self->doc, el, NULL);
    self->creating_el = el;
    self->drag_mode = DRAG_CREATE_SHAPE;
    spline_canvas_select_single (self, el->id);
  } else if (self->active_tool == SPLINE_TOOL_PEN) {
    if (self->overlay->pen_nodes->len >= 3) {
      SplinePathNode f = g_array_index (self->overlay->pen_nodes, SplinePathNode, 0);
      double fx, fy;
      spline_viewport_doc_to_screen (&self->viewport, f.x, f.y, &fx, &fy);
      if (hypot (sx - fx, sy - fy) <= 10.0) {
        commit_pen_path (self, TRUE);
        return;
      }
    }
    double px, py;
    spline_document_snap_point (self->doc, dx, dy, NULL, &px, &py, NULL);
    SplinePathNode nd = { .x = px, .y = py };
    g_array_append_val (self->overlay->pen_nodes, nd);
    self->drag_mode = DRAG_PEN_HANDLE;
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->active_tool == SPLINE_TOOL_PENCIL) {
    g_array_set_size (self->overlay->pencil_points, 0);
    SplinePoint pt = { dx, dy };
    g_array_append_val (self->overlay->pencil_points, pt);
    self->drag_mode = DRAG_PENCIL;
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->active_tool == SPLINE_TOOL_TEXT) {
    double tx, ty;
    spline_document_snap_point (self->doc, dx, dy, NULL, &tx, &ty, NULL);
    spline_document_push_undo (self->doc, "Add Text", NULL);
    g_autofree char *id = spline_document_next_id (self->doc, "text");
    SplineElement *el = spline_element_new (SPLINE_ELEM_TEXT, id);
    spline_style_clear (&el->style);
    spline_style_copy (&self->doc->default_style, &el->style);
    el->style.stroke.enabled = self->default_text_outline;
    if (self->default_text_fill) {
      if (el->style.fill.kind == SPLINE_FILL_NONE)
        el->style.fill.kind = SPLINE_FILL_SOLID;
    } else {
      el->style.fill.kind = SPLINE_FILL_NONE;
    }
    el->data.text.x = tx;
    el->data.text.y = ty + MAX (12.0, self->default_font_size * 0.8);
    g_free (el->data.text.font_family);
    el->data.text.font_family = g_strdup (self->default_font_family ? self->default_font_family : "Cantarell");
    el->data.text.font_size = self->default_font_size;
    el->data.text.bold = self->default_text_bold;
    el->data.text.italic = self->default_text_italic;
    el->data.text.align = self->default_text_align;
    spline_document_add_element (self->doc, el, NULL);
    spline_canvas_select_single (self, el->id);
    spline_canvas_emit_document_changed (self);
    spline_canvas_open_text_popover (self, el);
    spline_canvas_set_active_tool (self, SPLINE_TOOL_SELECT);
  } else if (self->active_tool == SPLINE_TOOL_EYEDROPPER) {
    SplineElement *hit = spline_document_hit_test (self->doc, dx, dy, 6.0 / MAX (0.2, self->viewport.zoom));
    if (hit) {
      if (shift) {
        spline_style_clear (&self->doc->default_style);
        spline_style_copy (&hit->style, &self->doc->default_style);
        if (g_hash_table_size (self->overlay->selection) > 0) {
          spline_document_push_undo (self->doc, "Sample Stroke", NULL);
          GHashTableIter it; gpointer k;
          g_hash_table_iter_init (&it, self->overlay->selection);
          while (g_hash_table_iter_next (&it, &k, NULL)) {
            SplineElement *sel = spline_document_find_element (self->doc, (const char *) k);
            if (sel) sel->style.stroke = hit->style.stroke;
          }
          spline_canvas_emit_document_changed (self);
        }
        g_signal_emit (self, signals[SIG_STATUS_HINT], 0, "Sampled stroke style");
      } else {
        spline_style_clear (&self->doc->default_style);
        spline_style_copy (&hit->style, &self->doc->default_style);
        if (g_hash_table_size (self->overlay->selection) > 0) {
          spline_document_push_undo (self->doc, "Sample Fill", NULL);
          GHashTableIter it; gpointer k;
          g_hash_table_iter_init (&it, self->overlay->selection);
          while (g_hash_table_iter_next (&it, &k, NULL)) {
            SplineElement *sel = spline_document_find_element (self->doc, (const char *) k);
            if (sel) {
              SplineStrokeStyle saved = sel->style.stroke;
              spline_style_clear (&sel->style);
              spline_style_copy (&hit->style, &sel->style);
              sel->style.stroke = saved;
            }
          }
          spline_canvas_emit_document_changed (self);
        }
        g_signal_emit (self, signals[SIG_STATUS_HINT], 0, "Sampled fill style");
      }
      notify_selection (self);
    }
  }
}

static void
on_drag_update (GtkGestureDrag *gesture, double ox, double oy, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  double sx = self->drag_start_sx + ox;
  double sy = self->drag_start_sy + oy;
  double dx, dy;
  spline_viewport_screen_to_doc (&self->viewport, sx, sy, &dx, &dy);
  g_signal_emit (self, signals[SIG_CURSOR_MOVED], 0, TRUE, dx, dy);

  GdkModifierType state = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (gesture));
  gboolean shift = (state & GDK_SHIFT_MASK) != 0;
  gboolean alt = (state & GDK_ALT_MASK) != 0;

  if (self->drag_mode == DRAG_PAN) {
    self->viewport.pan_x += sx - self->pan_last_sx;
    self->viewport.pan_y += sy - self->pan_last_sy;
    clamp_viewport (self);
    self->pan_last_sx = sx;
    self->pan_last_sy = sy;
    gtk_widget_queue_draw (GTK_WIDGET (self));
    return;
  }

  if (self->drag_mode == DRAG_MOVE) {
    if (!self->pushed_history && hypot (dx - self->start_doc.x, dy - self->start_doc.y) > 1.0) {
      spline_document_push_undo (self->doc, "Move", NULL);
      self->pushed_history = TRUE;
    }
    double tdx = dx - self->start_doc.x;
    double tdy = dy - self->start_doc.y;
    if (shift) {
      if (fabs (tdx) > fabs (tdy)) tdy = 0.0;
      else tdx = 0.0;
    }
    SplineRect cand = { self->combined_orig.x + tdx, self->combined_orig.y + tdy,
                        self->combined_orig.w, self->combined_orig.h };
    double sdx = 0.0, sdy = 0.0;
    g_array_set_size (self->overlay->guides, 0);
    spline_document_snap_rect_move (self->doc, cand, self->overlay->selection,
                                    &sdx, &sdy, self->overlay->guides);
    double target_x = self->combined_orig.x + tdx + sdx;
    double target_y = self->combined_orig.y + tdy + sdy;
    SplineRect cur_bb;
    if (spline_renderer_combined_selection_bbox (self->doc, self->overlay->selection, &cur_bb)) {
      double step_dx = target_x - cur_bb.x;
      double step_dy = target_y - cur_bb.y;
      GHashTableIter it; gpointer k;
      g_hash_table_iter_init (&it, self->overlay->selection);
      while (g_hash_table_iter_next (&it, &k, NULL)) {
        SplineElement *el = spline_document_find_element (self->doc, (const char *) k);
        if (el) spline_element_translate (el, step_dx, step_dy);
      }
      self->doc->modified = TRUE;
    }
    g_autofree char *btxt = g_strdup_printf ("Δ %.0f, %.0f", target_x - self->combined_orig.x,
                                             target_y - self->combined_orig.y);
    set_badge (self, btxt, (SplinePoint) { dx, dy });
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->drag_mode == DRAG_RESIZE) {
    if (!self->pushed_history) {
      spline_document_push_undo (self->doc, "Resize", NULL);
      self->pushed_history = TRUE;
    }
    SplineRect ob = self->combined_orig;
    double x1 = ob.x, y1 = ob.y, x2 = ob.x + ob.w, y2 = ob.y + ob.h;
    double snx, sny;
    g_array_set_size (self->overlay->guides, 0);
    spline_document_snap_point (self->doc, dx, dy, self->overlay->selection, &snx, &sny, self->overlay->guides);
    int h = self->resize_handle;
    gboolean has_w = (h == 0 || h == 6 || h == 7);
    gboolean has_e = (h == 2 || h == 3 || h == 4);
    gboolean has_n = (h == 0 || h == 1 || h == 2);
    gboolean has_s = (h == 4 || h == 5 || h == 6);
    if (has_w) x1 = MIN (x2 - 4.0, snx);
    if (has_e) x2 = MAX (x1 + 4.0, snx);
    if (has_n) y1 = MIN (y2 - 4.0, sny);
    if (has_s) y2 = MAX (y1 + 4.0, sny);

    double nw = MAX (4.0, x2 - x1), nh = MAX (4.0, y2 - y1);
    if (shift && ob.w > 1e-3 && ob.h > 1e-3 && (h == 0 || h == 2 || h == 4 || h == 6)) {
      double asp = ob.w / ob.h;
      if (nw / nh > asp) nw = nh * asp;
      else nh = nw / asp;
      if (has_w) x1 = x2 - nw;
      if (has_n) y1 = y2 - nh;
    }
    double sx_sc = nw / MAX (1.0, ob.w), sy_sc = nh / MAX (1.0, ob.h);
    for (guint i = 0; i < self->sel_origs->len; i++) {
      SelOrigState *s = g_ptr_array_index (self->sel_origs, i);
      SplineElement *el = spline_document_find_element (self->doc, s->id);
      if (el) {
        SplineRect nb = {
          x1 + (s->orig_bbox.x - ob.x) * sx_sc,
          y1 + (s->orig_bbox.y - ob.y) * sy_sc,
          MAX (1.0, s->orig_bbox.w * sx_sc),
          MAX (1.0, s->orig_bbox.h * sy_sc),
        };
        spline_element_resize_to_bbox (el, nb);
      }
    }
    self->doc->modified = TRUE;
    g_autofree char *btxt = g_strdup_printf ("%.0f × %.0f", nw, nh);
    set_badge (self, btxt, (SplinePoint) { dx, dy });
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->drag_mode == DRAG_ROTATE) {
    if (!self->pushed_history) {
      spline_document_push_undo (self->doc, "Rotate", NULL);
      self->pushed_history = TRUE;
    }
    double cx = self->combined_orig.x + self->combined_orig.w * 0.5;
    double cy = self->combined_orig.y + self->combined_orig.h * 0.5;
    double ang = atan2 (dy - cy, dx - cx) * (180.0 / M_PI);
    double delta = ang - self->rot_start_angle;
    if (shift) delta = round (delta / 15.0) * 15.0;
    for (guint i = 0; i < self->sel_origs->len; i++) {
      SelOrigState *s = g_ptr_array_index (self->sel_origs, i);
      SplineElement *el = spline_document_find_element (self->doc, s->id);
      if (el) el->rotation = fmod (s->orig_rotation + delta + 360.0, 360.0);
    }
    self->doc->modified = TRUE;
    g_autofree char *btxt = g_strdup_printf ("%+.1f°", delta);
    set_badge (self, btxt, (SplinePoint) { dx, dy });
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->drag_mode == DRAG_MARQUEE) {
    self->overlay->marquee_rect = (SplineRect) {
      self->start_doc.x, self->start_doc.y, dx - self->start_doc.x, dy - self->start_doc.y
    };
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->drag_mode == DRAG_CREATE_SHAPE && self->creating_el) {
    double snx, sny;
    g_array_set_size (self->overlay->guides, 0);
    g_autoptr (GHashTable) excl = g_hash_table_new (g_str_hash, g_str_equal);
    g_hash_table_add (excl, self->creating_el->id);
    spline_document_snap_point (self->doc, dx, dy, excl, &snx, &sny, self->overlay->guides);
    SplineElement *el = self->creating_el;
    char btxt[64] = { 0 };
    if (el->type == SPLINE_ELEM_LINE) {
      double tx = snx, ty = sny;
      if (shift) {
        double a = atan2 (ty - self->start_doc.y, tx - self->start_doc.x);
        double sa = round (a / (M_PI / 4.0)) * (M_PI / 4.0);
        double d = hypot (tx - self->start_doc.x, ty - self->start_doc.y);
        tx = self->start_doc.x + cos (sa) * d;
        ty = self->start_doc.y + sin (sa) * d;
      }
      el->data.line.x1 = self->start_doc.x; el->data.line.y1 = self->start_doc.y;
      el->data.line.x2 = tx; el->data.line.y2 = ty;
      g_snprintf (btxt, sizeof (btxt), "L %.0f", hypot (tx - self->start_doc.x, ty - self->start_doc.y));
    } else {
      SplineRect r = compute_drag_box (self->start_doc, (SplinePoint) { snx, sny }, shift, alt);
      if (el->type == SPLINE_ELEM_RECT) {
        el->data.rect.x = r.x; el->data.rect.y = r.y;
        el->data.rect.width = MAX (1.0, r.w); el->data.rect.height = MAX (1.0, r.h);
      } else if (el->type == SPLINE_ELEM_ELLIPSE) {
        el->data.ellipse.rx = MAX (1.0, r.w * 0.5); el->data.ellipse.ry = MAX (1.0, r.h * 0.5);
        el->data.ellipse.cx = r.x + el->data.ellipse.rx; el->data.ellipse.cy = r.y + el->data.ellipse.ry;
      } else if (el->type == SPLINE_ELEM_POLYGON) {
        el->data.poly.rx = MAX (1.0, r.w * 0.5); el->data.poly.ry = MAX (1.0, r.h * 0.5);
        el->data.poly.cx = r.x + el->data.poly.rx; el->data.poly.cy = r.y + el->data.poly.ry;
      }
      g_snprintf (btxt, sizeof (btxt), "%.0f × %.0f", r.w, r.h);
    }
    set_badge (self, btxt, (SplinePoint) { snx, sny });
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->drag_mode == DRAG_NODE_ANCHOR || self->drag_mode == DRAG_NODE_IN || self->drag_mode == DRAG_NODE_OUT) {
    SplineElement *pel = spline_document_find_element (self->doc, self->overlay->editing_path_id);
    if (!pel || pel->type != SPLINE_ELEM_PATH) return;
    if (!self->node_pushed) {
      spline_document_push_undo (self->doc, "Edit Path Node", NULL);
      self->node_pushed = TRUE;
    }
    SplineSubPath *sp = g_ptr_array_index (pel->data.path.subpaths, (guint) self->node_sp_idx);
    SplinePathNode *nd = &g_array_index (sp->nodes, SplinePathNode, (guint) self->node_idx);
    double lx, ly;
    SplineTransform inv = spline_transform_invert (spline_element_get_transform (pel));
    spline_transform_apply (inv, dx, dy, &lx, &ly);
    if (self->drag_mode == DRAG_NODE_ANCHOR) {
      double mvx = lx - nd->x, mvy = ly - nd->y;
      nd->x = lx; nd->y = ly;
      if (nd->has_in) { nd->in_x += mvx; nd->in_y += mvy; }
      if (nd->has_out) { nd->out_x += mvx; nd->out_y += mvy; }
    } else if (self->drag_mode == DRAG_NODE_IN) {
      nd->has_in = TRUE; nd->in_x = lx; nd->in_y = ly;
      if (nd->smooth && !alt && nd->has_out) {
        double dist = hypot (nd->out_x - nd->x, nd->out_y - nd->y);
        double ang = atan2 (nd->y - ly, nd->x - lx);
        nd->out_x = nd->x + cos (ang) * dist;
        nd->out_y = nd->y + sin (ang) * dist;
      }
    } else {
      nd->has_out = TRUE; nd->out_x = lx; nd->out_y = ly;
      if (nd->smooth && !alt && nd->has_in) {
        double dist = hypot (nd->in_x - nd->x, nd->in_y - nd->y);
        double ang = atan2 (nd->y - ly, nd->x - lx);
        nd->in_x = nd->x + cos (ang) * dist;
        nd->in_y = nd->y + sin (ang) * dist;
      }
    }
    self->doc->modified = TRUE;
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->drag_mode == DRAG_PEN_HANDLE && self->overlay->pen_nodes->len > 0) {
    SplinePathNode *cur = &g_array_index (self->overlay->pen_nodes, SplinePathNode, self->overlay->pen_nodes->len - 1);
    if (hypot (dx - cur->x, dy - cur->y) > 2.0) {
      cur->has_out = TRUE; cur->out_x = dx; cur->out_y = dy;
      cur->has_in = TRUE; cur->in_x = 2.0 * cur->x - dx; cur->in_y = 2.0 * cur->y - dy;
      cur->smooth = TRUE;
      gtk_widget_queue_draw (GTK_WIDGET (self));
    }
  } else if (self->drag_mode == DRAG_PENCIL && self->overlay->pencil_points->len > 0) {
    SplinePoint last = g_array_index (self->overlay->pencil_points, SplinePoint, self->overlay->pencil_points->len - 1);
    if (hypot (dx - last.x, dy - last.y) >= 2.5) {
      SplinePoint pt = { dx, dy };
      g_array_append_val (self->overlay->pencil_points, pt);
      gtk_widget_queue_draw (GTK_WIDGET (self));
    }
  }
}

static void
on_drag_end (GtkGestureDrag *gesture, double ox, double oy, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  GdkModifierType state = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (gesture));
  gboolean shift = (state & GDK_SHIFT_MASK) != 0;

  if (self->drag_mode == DRAG_PAN) {
    gtk_widget_set_cursor_from_name (GTK_WIDGET (self),
                                     (self->space_panning || self->active_tool == SPLINE_TOOL_PAN) ? "grab" : "default");
  } else if (self->drag_mode == DRAG_MARQUEE && self->overlay->has_marquee) {
    SplineRect r = spline_rect_normalize (self->overlay->marquee_rect);
    if (r.w > 3.0 || r.h > 3.0) {
      g_autoptr (GPtrArray) hits = spline_document_elements_in_rect (self->doc, r);
      if (!shift) g_hash_table_remove_all (self->overlay->selection);
      for (guint i = 0; i < hits->len; i++) {
        SplineElement *el = g_ptr_array_index (hits, i);
        g_hash_table_add (self->overlay->selection, g_strdup (el->id));
      }
      notify_selection (self);
    }
  } else if (self->drag_mode == DRAG_CREATE_SHAPE && self->creating_el) {
    SplineRect b = spline_element_local_bbox (self->creating_el);
    if (b.w < 3.0 && b.h < 3.0) {
      if (self->creating_el->type == SPLINE_ELEM_LINE) {
        self->creating_el->data.line.x2 = self->creating_el->data.line.x1 + 80.0;
        self->creating_el->data.line.y2 = self->creating_el->data.line.y1 + 80.0;
      } else {
        spline_element_resize_to_bbox (self->creating_el,
                                       (SplineRect) { self->start_doc.x, self->start_doc.y, 80.0, 80.0 });
      }
    }
    self->creating_el = NULL;
    spline_canvas_emit_document_changed (self);
    notify_selection (self);
  } else if (self->drag_mode == DRAG_PENCIL) {
    if (self->overlay->pencil_points->len >= 2) {
      g_autoptr (GArray) simp = spline_rdp_simplify (
          (const SplinePoint *) self->overlay->pencil_points->data,
          self->overlay->pencil_points->len, 2.2);
      g_autoptr (GArray) nodes = spline_fit_smooth_bezier (
          (const SplinePoint *) simp->data, simp->len, 0.2);
      spline_document_push_undo (self->doc, "Freehand Stroke", NULL);
      g_autofree char *id = spline_document_next_id (self->doc, "stroke");
      SplineElement *el = spline_element_new (SPLINE_ELEM_PATH, id);
      spline_style_clear (&el->style);
      spline_style_copy (&self->doc->default_style, &el->style);
      el->style.fill.kind = SPLINE_FILL_NONE;
      el->style.stroke.enabled = TRUE;
      SplineSubPath *sp = spline_subpath_new (FALSE);
      g_array_append_vals (sp->nodes, nodes->data, nodes->len);
      g_ptr_array_add (el->data.path.subpaths, sp);
      spline_document_add_element (self->doc, el, NULL);
      spline_canvas_select_single (self, el->id);
      spline_canvas_emit_document_changed (self);
    }
    g_array_set_size (self->overlay->pencil_points, 0);
  } else if (self->pushed_history || self->node_pushed) {
    spline_canvas_emit_document_changed (self);
  }

  (void) ox; (void) oy;
  clear_overlays_transient (self);
  self->drag_mode = DRAG_NONE;
  self->pushed_history = FALSE;
  self->node_pushed = FALSE;
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
on_drag_cancel (GtkGesture *g G_GNUC_UNUSED, GdkEventSequence *seq G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  if (self->drag_mode == DRAG_CREATE_SHAPE && self->creating_el) {
    SplineRect b = spline_element_local_bbox (self->creating_el);
    if (b.w < 5.0 && b.h < 5.0) {
      g_free (spline_document_undo (self->doc));
      spline_canvas_clear_selection (self);
    }
    self->creating_el = NULL;
  }
  clear_overlays_transient (self);
  self->drag_mode = DRAG_NONE;
  self->pushed_history = FALSE;
  self->node_pushed = FALSE;
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
on_mid_begin (GtkGestureDrag *g G_GNUC_UNUSED, double sx, double sy, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  self->middle_panning = TRUE;
  self->drag_start_sx = sx; self->drag_start_sy = sy;
  self->pan_last_sx = sx; self->pan_last_sy = sy;
  gtk_widget_set_cursor_from_name (GTK_WIDGET (self), "grabbing");
}

static void
on_mid_update (GtkGestureDrag *g G_GNUC_UNUSED, double ox, double oy, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  double sx = self->drag_start_sx + ox, sy = self->drag_start_sy + oy;
  self->viewport.pan_x += sx - self->pan_last_sx;
  self->viewport.pan_y += sy - self->pan_last_sy;
  clamp_viewport (self);
  self->pan_last_sx = sx; self->pan_last_sy = sy;
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
on_mid_end (GtkGestureDrag *g G_GNUC_UNUSED, double ox G_GNUC_UNUSED, double oy G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  self->middle_panning = FALSE;
  gtk_widget_set_cursor_from_name (GTK_WIDGET (self), "default");
}

static void
on_click_pressed (GtkGestureClick *gesture, int n_press, double sx, double sy, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  guint btn = gtk_gesture_single_get_current_button (GTK_GESTURE_SINGLE (gesture));
  double dx, dy;
  spline_viewport_screen_to_doc (&self->viewport, sx, sy, &dx, &dy);

  if (btn == 1 && n_press == 2) {
    if ((self->active_tool == SPLINE_TOOL_PEN || self->active_tool == SPLINE_TOOL_POLYLINE) &&
        self->overlay->pen_nodes->len >= 2) {
      commit_pen_path (self, FALSE);
      return;
    }
    if (self->active_tool == SPLINE_TOOL_SELECT) {
      SplineElement *hit = spline_document_hit_test (self->doc, dx, dy, 6.0 / MAX (0.2, self->viewport.zoom));
      if (hit && hit->type == SPLINE_ELEM_TEXT) {
        spline_canvas_select_single (self, hit->id);
        spline_canvas_open_text_popover (self, hit);
      } else if (hit && hit->type == SPLINE_ELEM_PATH) {
        g_free (self->overlay->editing_path_id);
        self->overlay->editing_path_id = g_strdup (hit->id);
        spline_canvas_select_single (self, hit->id);
        spline_canvas_set_active_tool (self, SPLINE_TOOL_NODE);
      }
      return;
    }
    if (self->active_tool == SPLINE_TOOL_NODE && self->overlay->editing_path_id) {
      SplineElement *pel = spline_document_find_element (self->doc, self->overlay->editing_path_id);
      if (!pel || pel->type != SPLINE_ELEM_PATH) return;
      DragMode nm = DRAG_NONE; int sp_i = -1, n_i = -1;
      if (hit_node_part (self, pel, sx, sy, &nm, &sp_i, &n_i) && nm == DRAG_NODE_ANCHOR) {
        spline_document_push_undo (self->doc, "Toggle Node Smooth", NULL);
        SplineSubPath *sp = g_ptr_array_index (pel->data.path.subpaths, (guint) sp_i);
        SplinePathNode *nd = &g_array_index (sp->nodes, SplinePathNode, (guint) n_i);
        nd->smooth = !nd->smooth;
        if (nd->smooth && !nd->has_in && !nd->has_out && sp->nodes->len >= 2) {
          SplinePathNode prev = g_array_index (sp->nodes, SplinePathNode, (guint) ((n_i - 1 + (int) sp->nodes->len) % (int) sp->nodes->len));
          SplinePathNode next = g_array_index (sp->nodes, SplinePathNode, (guint) ((n_i + 1) % (int) sp->nodes->len));
          double tx = (next.x - prev.x) * 0.2, ty = (next.y - prev.y) * 0.2;
          nd->has_in = nd->has_out = TRUE;
          nd->in_x = nd->x - tx; nd->in_y = nd->y - ty;
          nd->out_x = nd->x + tx; nd->out_y = nd->y + ty;
        } else if (!nd->smooth) {
          nd->has_in = nd->has_out = FALSE;
        }
        spline_canvas_emit_document_changed (self);
        gtk_widget_queue_draw (GTK_WIDGET (self));
        return;
      }
      /* Split segment on double click */
      double lx, ly;
      spline_transform_apply (spline_transform_invert (spline_element_get_transform (pel)), dx, dy, &lx, &ly);
      SplinePoint p = { lx, ly };
      double best_d = 1e30, best_t = 0.5;
      int best_sp = -1, best_seg = -1;
      for (guint s = 0; s < pel->data.path.subpaths->len; s++) {
        SplineSubPath *sp = g_ptr_array_index (pel->data.path.subpaths, s);
        guint n = sp->nodes->len;
        guint segs = sp->closed ? n : (n > 0 ? n - 1 : 0);
        for (guint i = 0; i < segs; i++) {
          SplinePathNode n0 = g_array_index (sp->nodes, SplinePathNode, i);
          SplinePathNode n1 = g_array_index (sp->nodes, SplinePathNode, (i + 1) % n);
          SplinePoint p0 = { n0.x, n0.y }, p3 = { n1.x, n1.y };
          double d, t = 0.5;
          if (!n0.has_out && !n1.has_in) {
            d = spline_dist_point_segment (p, p0, p3);
            double l = hypot (p3.x - p0.x, p3.y - p0.y);
            if (l > 1e-6) t = CLAMP (hypot (p.x - p0.x, p.y - p0.y) / l, 0.05, 0.95);
          } else {
            SplinePoint p1 = n0.has_out ? (SplinePoint) { n0.out_x, n0.out_y } : p0;
            SplinePoint p2 = n1.has_in ? (SplinePoint) { n1.in_x, n1.in_y } : p3;
            d = spline_dist_point_cubic (p, p0, p1, p2, p3, 20, &t);
          }
          if (d < best_d) { best_d = d; best_sp = (int) s; best_seg = (int) i; best_t = t; }
        }
      }
      if (best_sp >= 0 && best_d <= 10.0 / MAX (0.2, self->viewport.zoom)) {
        spline_document_push_undo (self->doc, "Insert Path Node", NULL);
        SplineSubPath *sp = g_ptr_array_index (pel->data.path.subpaths, (guint) best_sp);
        SplinePathNode *n0 = &g_array_index (sp->nodes, SplinePathNode, (guint) best_seg);
        SplinePathNode *n1 = &g_array_index (sp->nodes, SplinePathNode, (guint) ((best_seg + 1) % (int) sp->nodes->len));
        SplinePathNode nw = { 0 };
        if (!n0->has_out && !n1->has_in) {
          nw.x = n0->x + (n1->x - n0->x) * best_t;
          nw.y = n0->y + (n1->y - n0->y) * best_t;
        } else {
          SplinePoint p0 = { n0->x, n0->y }, p3 = { n1->x, n1->y };
          SplinePoint p1 = n0->has_out ? (SplinePoint) { n0->out_x, n0->out_y } : p0;
          SplinePoint p2 = n1->has_in ? (SplinePoint) { n1->in_x, n1->in_y } : p3;
          SplinePoint L[4], R[4];
          spline_split_cubic (p0, p1, p2, p3, best_t, L, R);
          n0->has_out = TRUE; n0->out_x = L[1].x; n0->out_y = L[1].y;
          n1->has_in = TRUE; n1->in_x = R[2].x; n1->in_y = R[2].y;
          nw = (SplinePathNode) {
            L[3].x, L[3].y, TRUE, L[2].x, L[2].y, TRUE, R[1].x, R[1].y, TRUE
          };
        }
        g_array_insert_val (sp->nodes, (guint) best_seg + 1, nw);
        self->overlay->selected_sp_idx = best_sp;
        self->overlay->selected_node_idx = best_seg + 1;
        spline_canvas_emit_document_changed (self);
        gtk_widget_queue_draw (GTK_WIDGET (self));
      }
    }
  } else if (btn == 3) {
    gtk_widget_grab_focus (GTK_WIDGET (self));
    SplineElement *hit = spline_document_hit_test (self->doc, dx, dy, 6.0 / MAX (0.2, self->viewport.zoom));
    if (hit && !g_hash_table_contains (self->overlay->selection, hit->id))
      spline_canvas_select_single (self, hit->id);
    GdkRectangle rect = { (int) sx, (int) sy, 1, 1 };
    gtk_popover_set_pointing_to (GTK_POPOVER (self->context_menu), &rect);
    gtk_popover_popup (GTK_POPOVER (self->context_menu));
  }
}

static void
on_motion (GtkEventControllerMotion *ctrl, double sx, double sy, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  self->has_pointer = TRUE;
  self->pointer_sx = sx;
  self->pointer_sy = sy;
  double dx, dy;
  spline_viewport_screen_to_doc (&self->viewport, sx, sy, &dx, &dy);
  g_signal_emit (self, signals[SIG_CURSOR_MOVED], 0, TRUE, dx, dy);

  if (self->drag_mode != DRAG_NONE) return;
  if ((self->active_tool == SPLINE_TOOL_PEN || self->active_tool == SPLINE_TOOL_POLYLINE) &&
      self->overlay->pen_nodes->len > 0) {
    GdkModifierType mstate = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (ctrl));
    gboolean shift = (mstate & GDK_SHIFT_MASK) != 0;
    double px = dx, py = dy;
    if (self->active_tool == SPLINE_TOOL_POLYLINE && shift) {
      SplinePathNode last = g_array_index (self->overlay->pen_nodes, SplinePathNode,
                                           self->overlay->pen_nodes->len - 1);
      snap_angle_45 (last.x, last.y, dx, dy, &px, &py);
    }
    self->overlay->has_pen_cursor = TRUE;
    self->overlay->pen_cursor_doc = (SplinePoint) { px, py };
    gboolean close_h = FALSE;
    if (self->overlay->pen_nodes->len >= 3) {
      SplinePathNode f = g_array_index (self->overlay->pen_nodes, SplinePathNode, 0);
      double fx, fy;
      spline_viewport_doc_to_screen (&self->viewport, f.x, f.y, &fx, &fy);
      close_h = hypot (sx - fx, sy - fy) <= 10.0;
    }
    self->overlay->pen_close_hover = close_h;
    gtk_widget_queue_draw (GTK_WIDGET (self));
  } else if (self->active_tool == SPLINE_TOOL_SELECT) {
    int h = hit_selection_handle (self, sx, sy);
    if (h >= 0) {
      static const char *cursors[9] = {
        "nwse-resize", "ns-resize", "nesw-resize", "ew-resize",
        "nwse-resize", "ns-resize", "nesw-resize", "ew-resize", "grab"
      };
      gtk_widget_set_cursor_from_name (GTK_WIDGET (self), cursors[h]);
    } else {
      SplineElement *hit = spline_document_hit_test (self->doc, dx, dy, 6.0 / MAX (0.2, self->viewport.zoom));
      const char *nid = hit ? hit->id : NULL;
      if (g_strcmp0 (self->overlay->hover_id, nid) != 0) {
        g_free (self->overlay->hover_id);
        self->overlay->hover_id = g_strdup (nid);
        gtk_widget_queue_draw (GTK_WIDGET (self));
      }
      gtk_widget_set_cursor_from_name (GTK_WIDGET (self), hit ? "grab" : "default");
    }
  }
}

static void
on_leave (GtkEventControllerMotion *ctrl G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  self->has_pointer = FALSE;
  g_signal_emit (self, signals[SIG_CURSOR_MOVED], 0, FALSE, 0.0, 0.0);
}

static gboolean
on_scroll (GtkEventControllerScroll *ctrl, double dx, double dy, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  GdkModifierType state = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (ctrl));
  GdkScrollUnit unit = gtk_event_controller_scroll_get_unit (ctrl);

  if (state & GDK_CONTROL_MASK) {
    double step_dy = (unit == GDK_SCROLL_UNIT_SURFACE) ? (dy / 40.0) : dy;
    double factor = pow (1.12, -step_dy);
    double ax = self->has_pointer ? self->pointer_sx : gtk_widget_get_width (GTK_WIDGET (self)) * 0.5;
    double ay = self->has_pointer ? self->pointer_sy : gtk_widget_get_height (GTK_WIDGET (self)) * 0.5;
    spline_viewport_zoom_at (&self->viewport, self->viewport.zoom * factor, ax, ay);
    clamp_viewport (self);
    g_signal_emit (self, signals[SIG_ZOOM_CHANGED], 0, self->viewport.zoom);
    gtk_widget_queue_draw (GTK_WIDGET (self));
    return TRUE;
  }

  /* Wayland/touchpad SURFACE unit delivers pixel deltas; WHEEL delivers discrete ticks */
  double scale = (unit == GDK_SCROLL_UNIT_SURFACE) ? 1.0 : 40.0;
  if (state & GDK_SHIFT_MASK) {
    double delta = (fabs (dx) > fabs (dy) ? dx : dy);
    self->viewport.pan_x -= delta * scale;
  } else {
    self->viewport.pan_x -= dx * scale;
    self->viewport.pan_y -= dy * scale;
  }
  clamp_viewport (self);
  gtk_widget_queue_draw (GTK_WIDGET (self));
  return TRUE;
}

static void
on_pinch_begin (GtkGesture *gesture, GdkEventSequence *seq, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  gtk_gesture_set_state (gesture, GTK_EVENT_SEQUENCE_CLAIMED);
  self->pinch_active = TRUE;
  self->pinch_base_zoom = self->viewport.zoom;
  self->pinch_zoom_unlocked = FALSE;
  self->pinch_unlock_scale = 1.0;

  GdkEvent *ev = gtk_gesture_get_last_event (gesture, seq);
  self->pinch_is_touchpad = (ev && gdk_event_get_event_type (ev) == GDK_TOUCHPAD_PINCH);

  double ax = 0.0, ay = 0.0;
  if (!self->pinch_is_touchpad && gtk_gesture_get_bounding_box_center (gesture, &ax, &ay)) {
    /* Touch midpoint already populated */
  } else if (self->has_pointer) {
    ax = self->pointer_sx;
    ay = self->pointer_sy;
  } else {
    ax = gtk_widget_get_width (GTK_WIDGET (self)) * 0.5;
    ay = gtk_widget_get_height (GTK_WIDGET (self)) * 0.5;
  }
  self->pinch_anchor_x = ax;
  self->pinch_anchor_y = ay;
  spline_viewport_screen_to_doc (&self->viewport, ax, ay, &self->pinch_doc_x, &self->pinch_doc_y);
}

static void
on_pinch_update (GtkGesture *gesture, GdkEventSequence *seq, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  if (!self->pinch_active || !gtk_gesture_is_recognized (gesture))
    return;
  GdkEvent *ev = gtk_gesture_get_last_event (gesture, seq);
  if (!ev) return;

  if (self->pinch_is_touchpad && gdk_event_get_event_type (ev) == GDK_TOUCHPAD_PINCH) {
    double tdx = 0.0, tdy = 0.0;
    gdk_touchpad_event_get_deltas (ev, &tdx, &tdy);
    self->pinch_anchor_x += tdx;
    self->pinch_anchor_y += tdy;
  } else if (!self->pinch_is_touchpad && gdk_event_get_event_type (ev) == GDK_TOUCH_UPDATE) {
    double ax, ay;
    if (gtk_gesture_get_bounding_box_center (gesture, &ax, &ay)) {
      self->pinch_anchor_x = ax;
      self->pinch_anchor_y = ay;
    }
  } else {
    return;
  }

  self->viewport.pan_x = self->pinch_anchor_x - self->pinch_doc_x * self->viewport.zoom;
  self->viewport.pan_y = self->pinch_anchor_y - self->pinch_doc_y * self->viewport.zoom;
  clamp_viewport (self);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
on_pinch_scale (GtkGestureZoom *gesture, double scale, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  if (!self->pinch_active)
    return;

  if (!self->pinch_is_touchpad) {
    double ax, ay;
    if (gtk_gesture_get_bounding_box_center (GTK_GESTURE (gesture), &ax, &ay)) {
      self->pinch_anchor_x = ax;
      self->pinch_anchor_y = ay;
    }
  }

  if (!self->pinch_zoom_unlocked && fabs (scale - 1.0) >= 0.08) {
    self->pinch_zoom_unlocked = TRUE;
    self->pinch_unlock_scale = MAX (0.1, scale);
  }

  double target_zoom = self->pinch_zoom_unlocked
                           ? CLAMP (self->pinch_base_zoom * (scale / self->pinch_unlock_scale), 0.1, 16.0)
                           : self->pinch_base_zoom;
  self->viewport.zoom = target_zoom;
  self->viewport.pan_x = self->pinch_anchor_x - self->pinch_doc_x * target_zoom;
  self->viewport.pan_y = self->pinch_anchor_y - self->pinch_doc_y * target_zoom;
  clamp_viewport (self);
  if (self->pinch_zoom_unlocked)
    g_signal_emit (self, signals[SIG_ZOOM_CHANGED], 0, self->viewport.zoom);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
on_pinch_end (GtkGesture *gesture G_GNUC_UNUSED,
              GdkEventSequence *seq G_GNUC_UNUSED,
              gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  self->pinch_active = FALSE;
  self->pinch_zoom_unlocked = FALSE;
}

static gboolean
on_key_pressed (GtkEventControllerKey *ctrl G_GNUC_UNUSED,
                guint keyval,
                guint keycode G_GNUC_UNUSED,
                GdkModifierType state,
                gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  if (state & GDK_CONTROL_MASK) return FALSE;
  const char *name = gdk_keyval_name (keyval);
  if (!name) return FALSE;

  if (g_strcmp0 (name, "space") == 0 && !self->space_panning) {
    self->space_panning = TRUE;
    gtk_widget_set_cursor_from_name (GTK_WIDGET (self), "grab");
    return TRUE;
  }

  if (self->active_tool == SPLINE_TOOL_PEN || self->active_tool == SPLINE_TOOL_POLYLINE) {
    if (g_strcmp0 (name, "Return") == 0 || g_strcmp0 (name, "KP_Enter") == 0) {
      commit_pen_path (self, FALSE);
      return TRUE;
    }
    if (g_strcmp0 (name, "Escape") == 0) {
      g_array_set_size (self->overlay->pen_nodes, 0);
      self->overlay->has_pen_cursor = FALSE;
      gtk_widget_queue_draw (GTK_WIDGET (self));
      return TRUE;
    }
    if (g_strcmp0 (name, "BackSpace") == 0 && self->overlay->pen_nodes->len > 0) {
      g_array_set_size (self->overlay->pen_nodes, self->overlay->pen_nodes->len - 1);
      gtk_widget_queue_draw (GTK_WIDGET (self));
      return TRUE;
    }
  }

  if (self->active_tool == SPLINE_TOOL_NODE &&
      (g_strcmp0 (name, "Delete") == 0 || g_strcmp0 (name, "BackSpace") == 0) &&
      self->overlay->editing_path_id && self->overlay->selected_sp_idx >= 0) {
    SplineElement *pel = spline_document_find_element (self->doc, self->overlay->editing_path_id);
    if (pel && pel->type == SPLINE_ELEM_PATH &&
        self->overlay->selected_sp_idx < (int) pel->data.path.subpaths->len) {
      SplineSubPath *sp = g_ptr_array_index (pel->data.path.subpaths, (guint) self->overlay->selected_sp_idx);
      if (sp->nodes->len > 2 && self->overlay->selected_node_idx >= 0 &&
          self->overlay->selected_node_idx < (int) sp->nodes->len) {
        spline_document_push_undo (self->doc, "Delete Path Node", NULL);
        g_array_remove_index (sp->nodes, (guint) self->overlay->selected_node_idx);
        self->overlay->selected_node_idx = -1;
        spline_canvas_emit_document_changed (self);
        gtk_widget_queue_draw (GTK_WIDGET (self));
        return TRUE;
      }
    }
  }

  double step = (state & GDK_SHIFT_MASK) ? 10.0 : 1.0;
  double ndx = 0.0, ndy = 0.0;
  if (g_strcmp0 (name, "Left") == 0) ndx = -step;
  else if (g_strcmp0 (name, "Right") == 0) ndx = step;
  else if (g_strcmp0 (name, "Up") == 0) ndy = -step;
  else if (g_strcmp0 (name, "Down") == 0) ndy = step;

  if ((ndx != 0.0 || ndy != 0.0) && g_hash_table_size (self->overlay->selection) > 0) {
    spline_document_push_undo (self->doc, "Nudge", "nudge");
    GHashTableIter it; gpointer k;
    g_hash_table_iter_init (&it, self->overlay->selection);
    while (g_hash_table_iter_next (&it, &k, NULL)) {
      SplineElement *el = spline_document_find_element (self->doc, (const char *) k);
      if (el) spline_element_translate (el, ndx, ndy);
    }
    self->doc->modified = TRUE;
    spline_canvas_emit_document_changed (self);
    gtk_widget_queue_draw (GTK_WIDGET (self));
    return TRUE;
  }

  if ((g_strcmp0 (name, "Delete") == 0 || g_strcmp0 (name, "BackSpace") == 0) &&
      g_hash_table_size (self->overlay->selection) > 0) {
    spline_document_push_undo (self->doc, "Delete", NULL);
    spline_document_remove_elements (self->doc, self->overlay->selection);
    spline_canvas_clear_selection (self);
    spline_canvas_emit_document_changed (self);
    return TRUE;
  }

  if (g_strcmp0 (name, "Escape") == 0 && g_hash_table_size (self->overlay->selection) > 0) {
    spline_canvas_clear_selection (self);
    return TRUE;
  }
  return FALSE;
}

static void
on_key_released (GtkEventControllerKey *ctrl G_GNUC_UNUSED,
                 guint keyval,
                 guint keycode G_GNUC_UNUSED,
                 GdkModifierType state G_GNUC_UNUSED,
                 gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  const char *name = gdk_keyval_name (keyval);
  if (g_strcmp0 (name, "space") == 0) {
    self->space_panning = FALSE;
    gtk_widget_set_cursor_from_name (GTK_WIDGET (self),
                                     self->active_tool == SPLINE_TOOL_PAN ? "grab" : "default");
  }
}

static void
on_commit_text_popover (GtkWidget *w G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvas *self = SPLINE_CANVAS (user_data);
  if (self->editing_text_id) {
    SplineElement *el = spline_document_find_element (self->doc, self->editing_text_id);
    if (el && el->type == SPLINE_ELEM_TEXT) {
      const char *txt = gtk_editable_get_text (GTK_EDITABLE (self->text_entry));
      if (g_strcmp0 (txt, el->data.text.text) != 0) {
        spline_document_push_undo (self->doc, "Edit Text", NULL);
        g_free (el->data.text.text);
        el->data.text.text = g_strdup (txt && *txt ? txt : "Text");
        self->doc->modified = TRUE;
        spline_canvas_emit_document_changed (self);
        notify_selection (self);
      }
    }
    g_clear_pointer (&self->editing_text_id, g_free);
  }
  gtk_popover_popdown (GTK_POPOVER (self->text_popover));
}

static void
spline_canvas_dispose (GObject *object)
{
  SplineCanvas *self = SPLINE_CANVAS (object);
  g_clear_pointer (&self->context_menu, gtk_widget_unparent);
  g_clear_pointer (&self->text_popover, gtk_widget_unparent);
  G_OBJECT_CLASS (spline_canvas_parent_class)->dispose (object);
}

static void
spline_canvas_finalize (GObject *object)
{
  SplineCanvas *self = SPLINE_CANVAS (object);
  g_clear_pointer (&self->overlay, spline_overlay_free);
  g_clear_pointer (&self->sel_origs, g_ptr_array_unref);
  g_free (self->editing_text_id);
  g_free (self->default_font_family);
  G_OBJECT_CLASS (spline_canvas_parent_class)->finalize (object);
}

static void
spline_canvas_class_init (SplineCanvasClass *klass)
{
  GObjectClass *oc = G_OBJECT_CLASS (klass);
  oc->dispose = spline_canvas_dispose;
  oc->finalize = spline_canvas_finalize;

  signals[SIG_DOCUMENT_CHANGED] = g_signal_new ("document-changed", G_TYPE_FROM_CLASS (klass),
                                                G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[SIG_SELECTION_CHANGED] = g_signal_new ("selection-changed", G_TYPE_FROM_CLASS (klass),
                                                 G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[SIG_TOOL_CHANGED] = g_signal_new ("tool-changed", G_TYPE_FROM_CLASS (klass),
                                            G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
  signals[SIG_ZOOM_CHANGED] = g_signal_new ("zoom-changed", G_TYPE_FROM_CLASS (klass),
                                            G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_DOUBLE);
  signals[SIG_CURSOR_MOVED] = g_signal_new ("cursor-moved", G_TYPE_FROM_CLASS (klass),
                                            G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3,
                                            G_TYPE_BOOLEAN, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
  signals[SIG_STATUS_HINT] = g_signal_new ("status-hint", G_TYPE_FROM_CLASS (klass),
                                           G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
spline_canvas_init (SplineCanvas *self)
{
  gtk_widget_set_hexpand (GTK_WIDGET (self), TRUE);
  gtk_widget_set_vexpand (GTK_WIDGET (self), TRUE);
  gtk_widget_set_focusable (GTK_WIDGET (self), TRUE);
  gtk_widget_set_can_focus (GTK_WIDGET (self), TRUE);

  spline_viewport_init (&self->viewport);
  self->overlay = spline_overlay_new ();
  self->sel_origs = g_ptr_array_new_with_free_func (sel_orig_free);
  self->active_tool = SPLINE_TOOL_SELECT;

  self->default_poly_sides = 6;
  self->default_star_points = 5;
  self->default_star_inner = 0.45;
  self->default_font_family = g_strdup ("Cantarell");
  self->default_font_size = 28.0;
  self->default_text_align = SPLINE_TEXT_LEFT;
  self->default_text_fill = TRUE;

  gtk_drawing_area_set_draw_func (GTK_DRAWING_AREA (self), on_draw, self, NULL);
  g_signal_connect (self, "resize", G_CALLBACK (on_canvas_resize), self);

  GtkGesture *drag = gtk_gesture_drag_new ();
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (drag), 1);
  g_signal_connect (drag, "drag-begin", G_CALLBACK (on_drag_begin), self);
  g_signal_connect (drag, "drag-update", G_CALLBACK (on_drag_update), self);
  g_signal_connect (drag, "drag-end", G_CALLBACK (on_drag_end), self);
  g_signal_connect (drag, "cancel", G_CALLBACK (on_drag_cancel), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (drag));

  GtkGesture *mid = gtk_gesture_drag_new ();
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (mid), 2);
  g_signal_connect (mid, "drag-begin", G_CALLBACK (on_mid_begin), self);
  g_signal_connect (mid, "drag-update", G_CALLBACK (on_mid_update), self);
  g_signal_connect (mid, "drag-end", G_CALLBACK (on_mid_end), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (mid));

  GtkGesture *click = gtk_gesture_click_new ();
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (click), 0);
  g_signal_connect (click, "pressed", G_CALLBACK (on_click_pressed), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (click));

  GtkEventController *motion = gtk_event_controller_motion_new ();
  g_signal_connect (motion, "motion", G_CALLBACK (on_motion), self);
  g_signal_connect (motion, "leave", G_CALLBACK (on_leave), self);
  gtk_widget_add_controller (GTK_WIDGET (self), motion);

  GtkEventController *scroll = gtk_event_controller_scroll_new (GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
  g_signal_connect (scroll, "scroll", G_CALLBACK (on_scroll), self);
  gtk_widget_add_controller (GTK_WIDGET (self), scroll);

  GtkGesture *pinch = gtk_gesture_zoom_new ();
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (pinch), GTK_PHASE_CAPTURE);
  g_signal_connect (pinch, "begin", G_CALLBACK (on_pinch_begin), self);
  g_signal_connect (pinch, "scale-changed", G_CALLBACK (on_pinch_scale), self);
  g_signal_connect (pinch, "update", G_CALLBACK (on_pinch_update), self);
  g_signal_connect (pinch, "end", G_CALLBACK (on_pinch_end), self);
  g_signal_connect (pinch, "cancel", G_CALLBACK (on_pinch_end), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (pinch));

  GtkEventController *key = gtk_event_controller_key_new ();
  g_signal_connect (key, "key-pressed", G_CALLBACK (on_key_pressed), self);
  g_signal_connect (key, "key-released", G_CALLBACK (on_key_released), self);
  gtk_widget_add_controller (GTK_WIDGET (self), key);

  /* Context menu */
  g_autoptr (GMenu) menu = g_menu_new ();
  g_autoptr (GMenu) s1 = g_menu_new ();
  g_menu_append (s1, "Cut", "win.cut");
  g_menu_append (s1, "Copy", "win.copy");
  g_menu_append (s1, "Paste", "win.paste");
  g_menu_append (s1, "Duplicate", "win.duplicate");
  g_menu_append_section (menu, NULL, G_MENU_MODEL (s1));

  g_autoptr (GMenu) s2 = g_menu_new ();
  g_menu_append (s2, "Bring to Front", "win.bring-front");
  g_menu_append (s2, "Send to Back", "win.send-back");
  g_menu_append (s2, "Group", "win.group");
  g_menu_append (s2, "Ungroup", "win.ungroup");
  g_menu_append (s2, "Convert to Path", "win.to-path");
  g_menu_append_section (menu, NULL, G_MENU_MODEL (s2));

  g_autoptr (GMenu) s3 = g_menu_new ();
  g_menu_append (s3, "Delete", "win.delete");
  g_menu_append_section (menu, NULL, G_MENU_MODEL (s3));

  self->context_menu = gtk_popover_menu_new_from_model (G_MENU_MODEL (menu));
  gtk_widget_set_parent (self->context_menu, GTK_WIDGET (self));
  gtk_popover_set_has_arrow (GTK_POPOVER (self->context_menu), FALSE);

  /* Inline text edit popover */
  self->text_popover = gtk_popover_new ();
  gtk_widget_set_parent (self->text_popover, GTK_WIDGET (self));
  GtkWidget *tbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_margin_top (tbox, 6);
  gtk_widget_set_margin_bottom (tbox, 6);
  gtk_widget_set_margin_start (tbox, 6);
  gtk_widget_set_margin_end (tbox, 6);
  self->text_entry = gtk_entry_new ();
  gtk_editable_set_width_chars (GTK_EDITABLE (self->text_entry), 22);
  g_signal_connect (self->text_entry, "activate", G_CALLBACK (on_commit_text_popover), self);
  gtk_box_append (GTK_BOX (tbox), self->text_entry);
  GtkWidget *apply_btn = gtk_button_new_with_label ("Apply");
  gtk_widget_add_css_class (apply_btn, "suggested-action");
  g_signal_connect (apply_btn, "clicked", G_CALLBACK (on_commit_text_popover), self);
  gtk_box_append (GTK_BOX (tbox), apply_btn);
  gtk_popover_set_child (GTK_POPOVER (self->text_popover), tbox);

  g_signal_connect_swapped (adw_style_manager_get_default (), "notify::dark",
                            G_CALLBACK (gtk_widget_queue_draw), self);
}

SplineCanvas *
spline_canvas_new (SplineDocument *doc)
{
  SplineCanvas *self = g_object_new (SPLINE_TYPE_CANVAS, NULL);
  self->doc = doc;
  return self;
}

void
spline_canvas_set_document (SplineCanvas *self, SplineDocument *doc, gboolean fit)
{
  self->doc = doc;
  g_hash_table_remove_all (self->overlay->selection);
  g_clear_pointer (&self->overlay->hover_id, g_free);
  g_clear_pointer (&self->overlay->editing_path_id, g_free);
  self->overlay->selected_sp_idx = -1;
  self->overlay->selected_node_idx = -1;
  clear_overlays_transient (self);
  if (fit && gtk_widget_get_width (GTK_WIDGET (self)) > 40) {
    spline_canvas_zoom_to_fit (self);
  } else {
    self->fitted_once = !fit;
    clamp_viewport (self);
  }
  notify_selection (self);
}

SplineDocument *spline_canvas_get_document (SplineCanvas *self) { return self->doc; }

void
spline_canvas_set_active_tool (SplineCanvas *self, SplineToolId tool_id)
{
  if (tool_id < 0 || tool_id >= SPLINE_TOOL_COUNT) return;
  if ((self->active_tool == SPLINE_TOOL_PEN || self->active_tool == SPLINE_TOOL_POLYLINE) &&
      tool_id != self->active_tool &&
      self->overlay->pen_nodes->len >= 2) {
    commit_pen_path (self, FALSE);
  } else if ((self->active_tool == SPLINE_TOOL_PEN || self->active_tool == SPLINE_TOOL_POLYLINE) &&
             tool_id != self->active_tool) {
    g_array_set_size (self->overlay->pen_nodes, 0);
    self->overlay->has_pen_cursor = FALSE;
  }

  if (tool_id == SPLINE_TOOL_NODE && !self->overlay->editing_path_id) {
    GHashTableIter it; gpointer k;
    g_hash_table_iter_init (&it, self->overlay->selection);
    while (g_hash_table_iter_next (&it, &k, NULL)) {
      const SplineElement *el = spline_document_find_element (self->doc, (const char *) k);
      if (el && el->type == SPLINE_ELEM_PATH) {
        self->overlay->editing_path_id = g_strdup (el->id);
        break;
      }
    }
  }

  self->active_tool = tool_id;
  self->overlay->active_tool = tool_id;
  clear_overlays_transient (self);
  gtk_widget_set_cursor_from_name (GTK_WIDGET (self),
                                   tool_id == SPLINE_TOOL_PAN ? "grab" :
                                   tool_id == SPLINE_TOOL_TEXT ? "text" :
                                   tool_id == SPLINE_TOOL_SELECT ? "default" : "crosshair");
  g_signal_emit (self, signals[SIG_STATUS_HINT], 0, TOOL_SPECS[tool_id].hint);
  g_signal_emit (self, signals[SIG_TOOL_CHANGED], 0, (int) tool_id);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

SplineToolId spline_canvas_get_active_tool (SplineCanvas *self) { return self->active_tool; }
SplineViewport *spline_canvas_get_viewport (SplineCanvas *self) { return &self->viewport; }
double spline_canvas_get_zoom (SplineCanvas *self) { return self->viewport.zoom; }

void
spline_canvas_set_zoom (SplineCanvas *self, double zoom)
{
  double cx = gtk_widget_get_width (GTK_WIDGET (self)) * 0.5;
  double cy = gtk_widget_get_height (GTK_WIDGET (self)) * 0.5;
  spline_viewport_zoom_at (&self->viewport, zoom, cx, cy);
  clamp_viewport (self);
  g_signal_emit (self, signals[SIG_ZOOM_CHANGED], 0, self->viewport.zoom);
  gtk_widget_queue_draw (GTK_WIDGET (self));
}

void
spline_canvas_zoom_to_fit (SplineCanvas *self)
{
  int w = gtk_widget_get_width (GTK_WIDGET (self));
  int h = gtk_widget_get_height (GTK_WIDGET (self));
  if (w > 20 && h > 20 && self->doc) {
    self->fitted_once = TRUE;
    spline_viewport_fit (&self->viewport, self->doc->width, self->doc->height, (double) w, (double) h, 48.0);
    clamp_viewport (self);
    g_signal_emit (self, signals[SIG_ZOOM_CHANGED], 0, self->viewport.zoom);
    gtk_widget_queue_draw (GTK_WIDGET (self));
  }
}

GHashTable *spline_canvas_get_selection (SplineCanvas *self) { return self->overlay->selection; }

void
spline_canvas_set_selection (SplineCanvas *self, GHashTable *ids)
{
  g_hash_table_remove_all (self->overlay->selection);
  if (ids) {
    GHashTableIter it; gpointer k;
    g_hash_table_iter_init (&it, ids);
    while (g_hash_table_iter_next (&it, &k, NULL))
      g_hash_table_add (self->overlay->selection, g_strdup ((const char *) k));
  }
  notify_selection (self);
}

void
spline_canvas_select_single (SplineCanvas *self, const char *id)
{
  g_hash_table_remove_all (self->overlay->selection);
  if (id) g_hash_table_add (self->overlay->selection, g_strdup (id));
  notify_selection (self);
}

void
spline_canvas_clear_selection (SplineCanvas *self)
{
  g_hash_table_remove_all (self->overlay->selection);
  notify_selection (self);
}

void
spline_canvas_open_text_popover (SplineCanvas *self, SplineElement *el)
{
  if (!el || el->type != SPLINE_ELEM_TEXT) return;
  g_free (self->editing_text_id);
  self->editing_text_id = g_strdup (el->id);
  gtk_editable_set_text (GTK_EDITABLE (self->text_entry), el->data.text.text ? el->data.text.text : "");
  SplineRect b = spline_element_world_bbox (el, NULL);
  double sx, sy;
  spline_viewport_doc_to_screen (&self->viewport, b.x + b.w * 0.5, b.y + b.h, &sx, &sy);
  int w = MAX (100, gtk_widget_get_width (GTK_WIDGET (self)));
  int h = MAX (100, gtk_widget_get_height (GTK_WIDGET (self)));
  GdkRectangle rect = { CLAMP ((int) sx, 8, w - 8), CLAMP ((int) sy, 8, h - 8), 1, 1 };
  gtk_popover_set_pointing_to (GTK_POPOVER (self->text_popover), &rect);
  gtk_popover_popup (GTK_POPOVER (self->text_popover));
  gtk_widget_grab_focus (self->text_entry);
}

void
spline_canvas_set_poly_sides (SplineCanvas *self, int sides)
{
  self->default_poly_sides = CLAMP (sides, 3, 24);
}

int
spline_canvas_get_poly_sides (SplineCanvas *self)
{
  return self->default_poly_sides;
}

void
spline_canvas_set_star_points (SplineCanvas *self, int points)
{
  self->default_star_points = CLAMP (points, 3, 24);
}

int
spline_canvas_get_star_points (SplineCanvas *self)
{
  return self->default_star_points;
}

void
spline_canvas_set_star_inner (SplineCanvas *self, double ratio)
{
  self->default_star_inner = CLAMP (ratio, 0.15, 0.90);
}

double
spline_canvas_get_star_inner (SplineCanvas *self)
{
  return self->default_star_inner;
}

void
spline_canvas_set_text_defaults (SplineCanvas *self,
                                 const char *font_family,
                                 double font_size,
                                 gboolean bold,
                                 gboolean italic,
                                 SplineTextAlign align,
                                 gboolean outline,
                                 gboolean fill)
{
  if (font_family && *font_family) {
    g_free (self->default_font_family);
    self->default_font_family = g_strdup (font_family);
  }
  self->default_font_size = CLAMP (font_size, 6.0, 256.0);
  self->default_text_bold = bold;
  self->default_text_italic = italic;
  self->default_text_align = align;
  self->default_text_outline = outline;
  self->default_text_fill = fill;
}

void
spline_canvas_get_text_defaults (SplineCanvas *self,
                                 const char **font_family,
                                 double *font_size,
                                 gboolean *bold,
                                 gboolean *italic,
                                 SplineTextAlign *align,
                                 gboolean *outline,
                                 gboolean *fill)
{
  if (font_family) *font_family = self->default_font_family;
  if (font_size) *font_size = self->default_font_size;
  if (bold) *bold = self->default_text_bold;
  if (italic) *italic = self->default_text_italic;
  if (align) *align = self->default_text_align;
  if (outline) *outline = self->default_text_outline;
  if (fill) *fill = self->default_text_fill;
}

void
spline_canvas_emit_document_changed (SplineCanvas *self)
{
  g_signal_emit (self, signals[SIG_DOCUMENT_CHANGED], 0);
}
