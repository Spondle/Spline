#include "spline-canvas-page.h"

#include <math.h>
#include "spline-geometry.h"
#include "spline-inspector.h"
#include "spline-io.h"
#include "spline-layers-panel.h"

enum {
  SIG_STATE_CHANGED,
  SIG_ACTION_REQUESTED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _SplineCanvasPage {
  AdwBin parent_instance;

  SplineDocument *doc;
  AdwToastOverlay *toast_overlay;
  AdwOverlaySplitView *split_view;
  GtkStack *center_stack;

  SplineCanvas *canvas;
  SplineInspector *inspector;
  SplineLayersPanel *layers_panel;

  GtkWidget *coords_hud;
  GtkWidget *osd_pill;
  GtkWidget *undo_btn;
  GtkWidget *redo_btn;
  GtkWidget *shapes_btn;
  GtkWidget *shapes_btn_icon;
  GtkWidget *shapes_popover;
  GtkWidget *color_btn;
  GtkWidget *color_popover;
  GtkWidget *color_swatch_preview;
  GtkWidget *width_btn;
  GtkWidget *width_popover;
  GtkScale *width_scale;

  GtkWidget *tool_btns[SPLINE_TOOL_COUNT];
  GtkWidget *shape_tiles[6]; /* rect, rrect, ellipse, line, poly, star */
  SplineToolId last_shape_tool;

  /* Shapes popover & sub-pills */
  GtkWidget *poly_pop_sides_spin;
  GtkWidget *poly_bar;
  GtkWidget *poly_sides_lbl;
  GtkWidget *poly_sides_spin;
  GtkWidget *poly_star_btn;
  GtkWidget *poly_inner_lbl;
  GtkWidget *poly_inner_spin;

  GtkWidget *text_bar;
  GtkWidget *text_font_btn;
  GtkWidget *text_size_spin;
  GtkWidget *text_bold_btn;
  GtkWidget *text_italic_btn;
  GtkWidget *text_align_btns[3];
  GtkWidget *text_outline_btn;
  GtkWidget *text_bg_fill_btn;
  GtkWidget *text_edit_btn;

  /* XML editor */
  AdwBanner *xml_banner;
  GtkTextView *xml_view;
  GtkTextBuffer *xml_buffer;

  gboolean xml_mode;
  gboolean cursor_inside;
  double cursor_x, cursor_y;
  gboolean syncing;
};

G_DEFINE_FINAL_TYPE (SplineCanvasPage, spline_canvas_page, ADW_TYPE_BIN)

static const SplineToolId SHAPE_TOOL_IDS[6] = {
  SPLINE_TOOL_RECT, SPLINE_TOOL_ROUNDED_RECT, SPLINE_TOOL_ELLIPSE,
  SPLINE_TOOL_LINE, SPLINE_TOOL_POLYGON, SPLINE_TOOL_STAR
};

static gboolean
is_shape_tool (SplineToolId id)
{
  return id >= SPLINE_TOOL_RECT && id <= SPLINE_TOOL_STAR;
}

static SplineElement *
find_single_selected_element (SplineCanvasPage *self)
{
  if (!self->doc || !self->canvas) return NULL;
  GHashTable *sel = spline_canvas_get_selection (self->canvas);
  if (!sel || g_hash_table_size (sel) != 1) return NULL;
  GHashTableIter it; gpointer k;
  g_hash_table_iter_init (&it, sel);
  if (g_hash_table_iter_next (&it, &k, NULL))
    return spline_document_find_element (self->doc, (const char *) k);
  return NULL;
}

static void
update_coords_hud (SplineCanvasPage *self)
{
  if (!self->coords_hud || !self->doc) return;
  g_autoptr (GString) s = g_string_new ("");
  if (self->cursor_inside)
    g_string_append_printf (s, "%.0f, %.0f px · ", self->cursor_x, self->cursor_y);

  SplineRect sel_bb;
  if (spline_renderer_combined_selection_bbox (self->doc, spline_canvas_get_selection (self->canvas), &sel_bb))
    g_string_append_printf (s, "Sel %.0f × %.0f · ", sel_bb.w, sel_bb.h);

  g_string_append_printf (s, "%.0f × %.0f px", self->doc->width, self->doc->height);
  gtk_label_set_text (GTK_LABEL (self->coords_hud), s->str);
}

static void
draw_dual_swatch (GtkDrawingArea *area G_GNUC_UNUSED,
                  cairo_t *cr,
                  int w,
                  int h,
                  gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  if (!self->doc) return;
  SplineStyle st = self->doc->default_style;
  GHashTable *sel = spline_canvas_get_selection (self->canvas);
  if (sel && g_hash_table_size (sel) > 0) {
    GHashTableIter it; gpointer k;
    g_hash_table_iter_init (&it, sel);
    if (g_hash_table_iter_next (&it, &k, NULL)) {
      const SplineElement *el = spline_document_find_element (self->doc, (const char *) k);
      if (el) st = el->style;
    }
  }

  /* Bottom-right: Stroke circle (Paint-style overlapping circles) */
  double sx = w * 0.65, sy = h * 0.63, sr = 7.5;
  if (st.stroke.enabled) {
    cairo_arc (cr, sx, sy, sr, 0, 2.0 * G_PI);
    cairo_set_source_rgba (cr, st.stroke.color.r, st.stroke.color.g, st.stroke.color.b, st.stroke.color.a);
    cairo_fill_preserve (cr);
    cairo_set_source_rgba (cr, 1.0, 1.0, 1.0, 0.85);
    cairo_set_line_width (cr, 1.2);
    cairo_stroke (cr);
  } else {
    cairo_arc (cr, sx, sy, sr, 0, 2.0 * G_PI);
    cairo_set_source_rgba (cr, 0.85, 0.85, 0.88, 0.45);
    cairo_fill_preserve (cr);
    cairo_set_source_rgba (cr, 0.0, 0.0, 0.0, 0.35);
    cairo_set_line_width (cr, 1.2);
    cairo_stroke (cr);
  }

  /* Top-left: Fill circle */
  double fx = w * 0.36, fy = h * 0.38, fr = 8.5;
  cairo_arc (cr, fx, fy, fr, 0, 2.0 * G_PI);
  if (st.fill.kind == SPLINE_FILL_NONE) {
    cairo_set_source_rgb (cr, 0.96, 0.96, 0.97);
    cairo_fill_preserve (cr);
    cairo_set_source_rgba (cr, 0.0, 0.0, 0.0, 0.35);
    cairo_set_line_width (cr, 1.0);
    cairo_stroke (cr);
    cairo_set_source_rgb (cr, 0.88, 0.11, 0.14);
    cairo_set_line_width (cr, 1.8);
    double d = fr * 0.62;
    cairo_move_to (cr, fx - d, fy + d);
    cairo_line_to (cr, fx + d, fy - d);
    cairo_stroke (cr);
  } else {
    SplineColor fc = st.fill.color;
    cairo_set_source_rgba (cr, fc.r, fc.g, fc.b, fc.a);
    cairo_fill_preserve (cr);
    cairo_set_source_rgba (cr, 0.0, 0.0, 0.0, 0.25);
    cairo_set_line_width (cr, 1.0);
    cairo_stroke (cr);
  }
}

static void
apply_palette_color (SplineCanvasPage *self, const char *hex, gboolean is_stroke)
{
  GHashTable *sel = spline_canvas_get_selection (self->canvas);
  if (sel && g_hash_table_size (sel) > 0) {
    spline_document_push_undo (self->doc, is_stroke ? "Set Stroke" : "Set Fill", NULL);
    GHashTableIter it; gpointer k;
    g_hash_table_iter_init (&it, sel);
    while (g_hash_table_iter_next (&it, &k, NULL)) {
      SplineElement *el = spline_document_find_element (self->doc, (const char *) k);
      if (!el) continue;
      if (is_stroke) {
        if (!hex) el->style.stroke.enabled = FALSE;
        else { el->style.stroke.enabled = TRUE; el->style.stroke.color = spline_color_from_hex (hex); }
      } else {
        if (!hex) el->style.fill.kind = SPLINE_FILL_NONE;
        else { el->style.fill.kind = SPLINE_FILL_SOLID; el->style.fill.color = spline_color_from_hex (hex); }
      }
    }
    self->doc->modified = TRUE;
  }
  if (is_stroke) {
    if (!hex) self->doc->default_style.stroke.enabled = FALSE;
    else { self->doc->default_style.stroke.enabled = TRUE; self->doc->default_style.stroke.color = spline_color_from_hex (hex); }
  } else {
    if (!hex) self->doc->default_style.fill.kind = SPLINE_FILL_NONE;
    else { self->doc->default_style.fill.kind = SPLINE_FILL_SOLID; self->doc->default_style.fill.color = spline_color_from_hex (hex); }
  }
  spline_canvas_page_sync_controls (self);
  gtk_widget_queue_draw (GTK_WIDGET (self->canvas));
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void
on_swatch_left_click (GtkGestureClick *g, int np G_GNUC_UNUSED, double x G_GNUC_UNUSED, double y G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvasPage *self = g_object_get_data (G_OBJECT (g), "page");
  const char *hex = (const char *) user_data;
  GdkModifierType st = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (g));
  apply_palette_color (self, hex, (st & GDK_SHIFT_MASK) != 0);
}

static void
on_swatch_right_click (GtkGestureClick *g, int np G_GNUC_UNUSED, double x G_GNUC_UNUSED, double y G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvasPage *self = g_object_get_data (G_OBJECT (g), "page");
  const char *hex = (const char *) user_data;
  apply_palette_color (self, hex, TRUE);
}

static void
on_tool_btn_toggled (GtkToggleButton *btn, gpointer user_data)
{
  SplineCanvasPage *self = g_object_get_data (G_OBJECT (btn), "page");
  if (self->syncing || !gtk_toggle_button_get_active (btn)) return;
  SplineToolId tid = (SplineToolId) GPOINTER_TO_INT (user_data);
  spline_canvas_set_active_tool (self->canvas, tid);
}

static void
on_shape_tile_toggled (GtkToggleButton *btn, gpointer user_data)
{
  SplineCanvasPage *self = g_object_get_data (G_OBJECT (btn), "page");
  if (self->syncing || !gtk_toggle_button_get_active (btn)) return;
  SplineToolId tid = (SplineToolId) GPOINTER_TO_INT (user_data);
  self->last_shape_tool = tid;
  gtk_popover_popdown (GTK_POPOVER (self->shapes_popover));
  spline_canvas_set_active_tool (self->canvas, tid);
}

static void
on_poly_sides_apply (SplineCanvasPage *self, int sides, gboolean force_poly_tool)
{
  sides = CLAMP (sides, 3, 24);
  SplineToolId tid = spline_canvas_get_active_tool (self->canvas);
  SplineElement *single = find_single_selected_element (self);

  if (force_poly_tool && tid != SPLINE_TOOL_POLYGON && tid != SPLINE_TOOL_STAR)
    spline_canvas_set_active_tool (self->canvas, SPLINE_TOOL_POLYGON);

  gboolean use_star = (single && single->type == SPLINE_ELEM_POLYGON)
                          ? single->data.poly.is_star
                          : (spline_canvas_get_active_tool (self->canvas) == SPLINE_TOOL_STAR);
  if (use_star) spline_canvas_set_star_points (self->canvas, sides);
  else spline_canvas_set_poly_sides (self->canvas, sides);

  if (single && single->type == SPLINE_ELEM_POLYGON && self->doc) {
    spline_document_push_undo (self->doc, "Polygon Sides", "osd-poly");
    single->data.poly.sides = sides;
    self->doc->modified = TRUE;
  }
  spline_canvas_page_sync_controls (self);
  gtk_widget_queue_draw (GTK_WIDGET (self->canvas));
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void
on_poly_preset_clicked (GtkButton *btn, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  int sides = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (btn), "poly-sides"));
  gboolean from_pop = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (btn), "from-popover"));
  if (from_pop)
    gtk_popover_popdown (GTK_POPOVER (self->shapes_popover));
  on_poly_sides_apply (self, sides, from_pop);
}

static void
on_poly_spin_changed (GtkSpinButton *spin, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  if (self->syncing) return;
  on_poly_sides_apply (self, gtk_spin_button_get_value_as_int (spin), FALSE);
}

static void
on_poly_star_toggled (GtkToggleButton *btn, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  if (self->syncing) return;
  gboolean star = gtk_toggle_button_get_active (btn);
  SplineElement *single = find_single_selected_element (self);
  if (single && single->type == SPLINE_ELEM_POLYGON && self->doc) {
    spline_document_push_undo (self->doc, "Toggle Star Mode", "osd-poly");
    single->data.poly.is_star = star;
    self->doc->modified = TRUE;
  } else {
    spline_canvas_set_active_tool (self->canvas, star ? SPLINE_TOOL_STAR : SPLINE_TOOL_POLYGON);
  }
  spline_canvas_page_sync_controls (self);
  gtk_widget_queue_draw (GTK_WIDGET (self->canvas));
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void
on_poly_inner_changed (GtkSpinButton *spin, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  if (self->syncing) return;
  double ratio = gtk_spin_button_get_value (spin);
  spline_canvas_set_star_inner (self->canvas, ratio);
  SplineElement *single = find_single_selected_element (self);
  if (single && single->type == SPLINE_ELEM_POLYGON && self->doc) {
    spline_document_push_undo (self->doc, "Star Inner Ratio", "osd-poly");
    single->data.poly.inner_ratio = ratio;
    self->doc->modified = TRUE;
  }
  spline_canvas_page_sync_controls (self);
  gtk_widget_queue_draw (GTK_WIDGET (self->canvas));
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void
apply_text_bar_options (SplineCanvasPage *self)
{
  if (self->syncing || !self->canvas) return;

  PangoFontDescription *desc = gtk_font_dialog_button_get_font_desc (GTK_FONT_DIALOG_BUTTON (self->text_font_btn));
  const char *family = (desc && pango_font_description_get_family (desc))
                           ? pango_font_description_get_family (desc)
                           : "Cantarell";
  double fsize = gtk_spin_button_get_value (GTK_SPIN_BUTTON (self->text_size_spin));
  gboolean bold = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (self->text_bold_btn));
  gboolean italic = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (self->text_italic_btn));
  SplineTextAlign align = SPLINE_TEXT_LEFT;
  for (int i = 0; i < 3; i++) {
    if (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (self->text_align_btns[i]))) {
      align = (SplineTextAlign) i;
      break;
    }
  }
  gboolean outline = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (self->text_outline_btn));
  gboolean fill = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (self->text_bg_fill_btn));

  spline_canvas_set_text_defaults (self->canvas, family, fsize, bold, italic, align, outline, fill);

  SplineElement *single = find_single_selected_element (self);
  if (single && single->type == SPLINE_ELEM_TEXT && self->doc) {
    spline_document_push_undo (self->doc, "Text Options", "osd-text");
    g_free (single->data.text.font_family);
    single->data.text.font_family = g_strdup (family);
    single->data.text.font_size = fsize;
    single->data.text.bold = bold;
    single->data.text.italic = italic;
    single->data.text.align = align;
    single->style.stroke.enabled = outline;
    if (outline && single->style.stroke.width <= 0.0)
      single->style.stroke.width = 1.5;
    single->style.fill.kind = fill ? SPLINE_FILL_SOLID : SPLINE_FILL_NONE;
    self->doc->modified = TRUE;
  }
  spline_canvas_page_sync_controls (self);
  gtk_widget_queue_draw (GTK_WIDGET (self->canvas));
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void on_text_font_cb (GObject *o G_GNUC_UNUSED, GParamSpec *p G_GNUC_UNUSED, gpointer d) { apply_text_bar_options (SPLINE_CANVAS_PAGE (d)); }
static void on_text_spin_cb (GtkSpinButton *s G_GNUC_UNUSED, gpointer d) { apply_text_bar_options (SPLINE_CANVAS_PAGE (d)); }
static void on_text_btn_cb (GtkToggleButton *b G_GNUC_UNUSED, gpointer d) { apply_text_bar_options (SPLINE_CANVAS_PAGE (d)); }

static void
on_text_align_cb (GtkToggleButton *b, gpointer user_data)
{
  if (!gtk_toggle_button_get_active (b)) return;
  apply_text_bar_options (SPLINE_CANVAS_PAGE (user_data));
}

static void
on_text_edit_btn_clicked (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  SplineElement *single = find_single_selected_element (self);
  if (single && single->type == SPLINE_ELEM_TEXT)
    spline_canvas_open_text_popover (self->canvas, single);
}

static void
on_width_scale_changed (GtkRange *range, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  if (self->syncing || !self->doc) return;
  double w = gtk_range_get_value (range);
  self->doc->default_style.stroke.width = w;
  GHashTable *sel = spline_canvas_get_selection (self->canvas);
  if (sel && g_hash_table_size (sel) > 0) {
    spline_document_push_undo (self->doc, "Stroke Width", "osd-sw");
    GHashTableIter it; gpointer k;
    g_hash_table_iter_init (&it, sel);
    while (g_hash_table_iter_next (&it, &k, NULL)) {
      SplineElement *el = spline_document_find_element (self->doc, (const char *) k);
      if (el) { el->style.stroke.enabled = TRUE; el->style.stroke.width = w; }
    }
    self->doc->modified = TRUE;
  }
  spline_canvas_page_sync_controls (self);
  gtk_widget_queue_draw (GTK_WIDGET (self->canvas));
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void
on_canvas_doc_changed (SplineCanvas *c G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  spline_canvas_page_sync_controls (self);
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void
on_canvas_sel_changed (SplineCanvas *c G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  spline_canvas_page_sync_controls (self);
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void
on_canvas_tool_changed (SplineCanvas *c G_GNUC_UNUSED, int tid G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  spline_canvas_page_sync_controls (self);
}

static void
on_canvas_zoom_changed (SplineCanvas *c G_GNUC_UNUSED, double zoom G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void
on_canvas_cursor_moved (SplineCanvas *c G_GNUC_UNUSED,
                        gboolean inside,
                        double x,
                        double y,
                        gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  self->cursor_inside = inside;
  self->cursor_x = x;
  self->cursor_y = y;
  update_coords_hud (self);
}

static void
on_inspector_changed (SplineInspector *insp G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  spline_layers_panel_refresh (self->layers_panel, self->doc, spline_canvas_get_selection (self->canvas));
  update_coords_hud (self);
  gtk_widget_queue_draw (self->color_swatch_preview);
  gtk_widget_queue_draw (GTK_WIDGET (self->canvas));
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void
on_inspector_action (SplineInspector *insp G_GNUC_UNUSED, const char *act, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  g_signal_emit (self, signals[SIG_ACTION_REQUESTED], 0, act);
}

static void
on_layers_doc_changed (SplineLayersPanel *lp G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  spline_canvas_page_sync_controls (self);
  gtk_widget_queue_draw (GTK_WIDGET (self->canvas));
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
}

static void
on_layers_sel_changed (SplineLayersPanel *lp G_GNUC_UNUSED, GHashTable *sel, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  spline_canvas_set_selection (self->canvas, sel);
}

static void
on_copy_xml_clicked (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (user_data);
  GtkTextIter s, e;
  gtk_text_buffer_get_bounds (self->xml_buffer, &s, &e);
  g_autofree char *txt = gtk_text_buffer_get_text (self->xml_buffer, &s, &e, FALSE);
  gdk_clipboard_set_text (gdk_display_get_clipboard (gdk_display_get_default ()), txt);
  spline_canvas_page_toast (self, "SVG source copied to clipboard");
}

gboolean
spline_canvas_page_apply_xml (SplineCanvasPage *self, gboolean exit_xml_mode)
{
  GtkTextIter s, e;
  gtk_text_buffer_get_bounds (self->xml_buffer, &s, &e);
  g_autofree char *txt = gtk_text_buffer_get_text (self->xml_buffer, &s, &e, FALSE);
  g_autoptr (GError) err = NULL;
  SplineDocument *ndoc = spline_io_import_svg_text (txt, strlen (txt), &err);
  if (!ndoc) {
    g_autofree char *msg = g_strdup_printf ("Invalid SVG XML: %s", err ? err->message : "Parse error");
    adw_banner_set_title (self->xml_banner, msg);
    adw_banner_set_revealed (self->xml_banner, TRUE);
    return FALSE;
  }
  adw_banner_set_revealed (self->xml_banner, FALSE);
  ndoc->show_grid = self->doc->show_grid;
  ndoc->snap_to_grid = self->doc->snap_to_grid;
  ndoc->snap_to_objects = self->doc->snap_to_objects;
  if (self->doc->file) spline_document_set_file (ndoc, self->doc->file);
  ndoc->modified = TRUE;

  spline_canvas_page_set_document (self, ndoc, FALSE);
  if (exit_xml_mode) {
    spline_canvas_page_set_xml_mode (self, FALSE);
    spline_canvas_page_toast (self, "Applied XML changes to canvas");
  }
  g_signal_emit (self, signals[SIG_STATE_CHANGED], 0);
  return TRUE;
}

static void
on_apply_xml_clicked (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  spline_canvas_page_apply_xml (SPLINE_CANVAS_PAGE (user_data), TRUE);
}

static GtkWidget *
build_osd_toolbar (SplineCanvasPage *self)
{
  GtkWidget *pill = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_add_css_class (pill, "spline-osd-pill");
  gtk_widget_set_halign (pill, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (pill, GTK_ALIGN_END);
  gtk_widget_set_margin_bottom (pill, 16);

  /* Undo / Redo */
  self->undo_btn = gtk_button_new_from_icon_name ("edit-undo-symbolic");
  gtk_widget_add_css_class (self->undo_btn, "flat");
  gtk_widget_set_tooltip_text (self->undo_btn, "Undo (Ctrl+Z)");
  gtk_actionable_set_action_name (GTK_ACTIONABLE (self->undo_btn), "win.undo");
  gtk_box_append (GTK_BOX (pill), self->undo_btn);

  self->redo_btn = gtk_button_new_from_icon_name ("edit-redo-symbolic");
  gtk_widget_add_css_class (self->redo_btn, "flat");
  gtk_widget_set_tooltip_text (self->redo_btn, "Redo (Ctrl+Shift+Z)");
  gtk_actionable_set_action_name (GTK_ACTIONABLE (self->redo_btn), "win.redo");
  gtk_box_append (GTK_BOX (pill), self->redo_btn);

  gtk_box_append (GTK_BOX (pill), gtk_separator_new (GTK_ORIENTATION_VERTICAL));

  /* Select & Node Edit */
  GtkToggleButton *anchor = NULL;
  const SplineToolId primary_tools[] = { SPLINE_TOOL_SELECT, SPLINE_TOOL_NODE };
  for (int i = 0; i < 2; i++) {
    const SplineToolSpec *sp = spline_canvas_get_tool_spec (primary_tools[i]);
    GtkWidget *tb = gtk_toggle_button_new ();
    gtk_widget_add_css_class (tb, "flat");
    gtk_button_set_icon_name (GTK_BUTTON (tb), sp->icon_name);
    g_autofree char *tip = g_strdup_printf ("%s (%s)", sp->label, sp->shortcut);
    gtk_widget_set_tooltip_text (tb, tip);
    if (!anchor) { anchor = GTK_TOGGLE_BUTTON (tb); gtk_toggle_button_set_active (anchor, TRUE); }
    else gtk_toggle_button_set_group (GTK_TOGGLE_BUTTON (tb), anchor);
    g_object_set_data (G_OBJECT (tb), "page", self);
    g_signal_connect (tb, "toggled", G_CALLBACK (on_tool_btn_toggled), GINT_TO_POINTER (sp->id));
    self->tool_btns[sp->id] = tb;
    gtk_box_append (GTK_BOX (pill), tb);
  }

  /* Shapes MenuButton (just like Paint's Shapes tile popover!) */
  self->shapes_btn = gtk_menu_button_new ();
  gtk_widget_add_css_class (self->shapes_btn, "flat");
  gtk_widget_add_css_class (self->shapes_btn, "spline-shapes-button");
  gtk_widget_set_tooltip_text (self->shapes_btn, "Shapes (R / U / O / L / P / S)");
  GtkWidget *sbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
  self->shapes_btn_icon = gtk_image_new_from_icon_name ("tool-rect-symbolic");
  gtk_box_append (GTK_BOX (sbox), self->shapes_btn_icon);
  gtk_box_append (GTK_BOX (sbox), gtk_image_new_from_icon_name ("pan-down-symbolic"));
  gtk_menu_button_set_child (GTK_MENU_BUTTON (self->shapes_btn), sbox);

  self->shapes_popover = gtk_popover_new ();
  GtkWidget *sbox_pop = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  gtk_widget_set_margin_top (sbox_pop, 8);
  gtk_widget_set_margin_bottom (sbox_pop, 8);
  gtk_widget_set_margin_start (sbox_pop, 8);
  gtk_widget_set_margin_end (sbox_pop, 8);

  GtkWidget *sgrid = gtk_grid_new ();
  gtk_widget_set_halign (sgrid, GTK_ALIGN_CENTER);
  gtk_grid_set_row_spacing (GTK_GRID (sgrid), 4);
  gtk_grid_set_column_spacing (GTK_GRID (sgrid), 4);

  GtkToggleButton *tile_anchor = NULL;
  for (int i = 0; i < 6; i++) {
    const SplineToolSpec *sp = spline_canvas_get_tool_spec (SHAPE_TOOL_IDS[i]);
    GtkWidget *tile = gtk_toggle_button_new ();
    gtk_widget_add_css_class (tile, "spline-shape-tile");
    gtk_button_set_icon_name (GTK_BUTTON (tile), sp->icon_name);
    g_autofree char *tip = g_strdup_printf ("%s (%s)", sp->label, sp->shortcut);
    gtk_widget_set_tooltip_text (tile, tip);
    if (!tile_anchor) tile_anchor = GTK_TOGGLE_BUTTON (tile);
    else gtk_toggle_button_set_group (GTK_TOGGLE_BUTTON (tile), tile_anchor);
    g_object_set_data (G_OBJECT (tile), "page", self);
    g_signal_connect (tile, "toggled", G_CALLBACK (on_shape_tile_toggled), GINT_TO_POINTER (sp->id));
    self->shape_tiles[i] = tile;
    gtk_grid_attach (GTK_GRID (sgrid), tile, i % 3, i / 3, 1, 1);
  }
  gtk_box_append (GTK_BOX (sbox_pop), sgrid);
  gtk_box_append (GTK_BOX (sbox_pop), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL));

  GtkWidget *ps_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  GtkWidget *ps_lbl = gtk_label_new ("Sides");
  gtk_widget_add_css_class (ps_lbl, "spline-dim-label");
  gtk_box_append (GTK_BOX (ps_row), ps_lbl);
  static const int POLY_PRESETS[] = { 3, 4, 5, 6, 8 };
  static const char *const POLY_TIPS[] = {
    "Triangle (3 sides)", "Diamond (4 sides)", "Pentagon (5 sides)",
    "Hexagon (6 sides)", "Octagon (8 sides)"
  };
  for (gsize i = 0; i < G_N_ELEMENTS (POLY_PRESETS); i++) {
    g_autofree char *lbl = g_strdup_printf ("%d", POLY_PRESETS[i]);
    GtkWidget *pb = gtk_button_new_with_label (lbl);
    gtk_widget_add_css_class (pb, "flat");
    gtk_widget_add_css_class (pb, "spline-preset-btn");
    gtk_widget_set_tooltip_text (pb, POLY_TIPS[i]);
    g_object_set_data (G_OBJECT (pb), "poly-sides", GINT_TO_POINTER (POLY_PRESETS[i]));
    g_object_set_data (G_OBJECT (pb), "from-popover", GINT_TO_POINTER (1));
    g_signal_connect (pb, "clicked", G_CALLBACK (on_poly_preset_clicked), self);
    gtk_box_append (GTK_BOX (ps_row), pb);
  }
  self->poly_pop_sides_spin = gtk_spin_button_new_with_range (3.0, 24.0, 1.0);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (self->poly_pop_sides_spin), 6.0);
  gtk_widget_set_tooltip_text (self->poly_pop_sides_spin, "Polygon / Star Sides (3–24)");
  g_signal_connect (self->poly_pop_sides_spin, "value-changed", G_CALLBACK (on_poly_spin_changed), self);
  gtk_box_append (GTK_BOX (ps_row), self->poly_pop_sides_spin);
  gtk_box_append (GTK_BOX (sbox_pop), ps_row);

  gtk_popover_set_child (GTK_POPOVER (self->shapes_popover), sbox_pop);
  gtk_menu_button_set_popover (GTK_MENU_BUTTON (self->shapes_btn), self->shapes_popover);
  gtk_box_append (GTK_BOX (pill), self->shapes_btn);

  /* Pen, Pencil, Text, Eyedropper */
  const SplineToolId draw_tools[] = {
    SPLINE_TOOL_PEN, SPLINE_TOOL_PENCIL, SPLINE_TOOL_TEXT, SPLINE_TOOL_EYEDROPPER
  };
  for (int i = 0; i < 4; i++) {
    const SplineToolSpec *sp = spline_canvas_get_tool_spec (draw_tools[i]);
    GtkWidget *tb = gtk_toggle_button_new ();
    gtk_widget_add_css_class (tb, "flat");
    gtk_button_set_icon_name (GTK_BUTTON (tb), sp->icon_name);
    g_autofree char *tip = g_strdup_printf ("%s (%s)", sp->label, sp->shortcut);
    gtk_widget_set_tooltip_text (tb, tip);
    gtk_toggle_button_set_group (GTK_TOGGLE_BUTTON (tb), anchor);
    g_object_set_data (G_OBJECT (tb), "page", self);
    g_signal_connect (tb, "toggled", G_CALLBACK (on_tool_btn_toggled), GINT_TO_POINTER (sp->id));
    self->tool_btns[sp->id] = tb;
    gtk_box_append (GTK_BOX (pill), tb);
  }

  gtk_box_append (GTK_BOX (pill), gtk_separator_new (GTK_ORIENTATION_VERTICAL));

  /* Paint-style dual Fill/Stroke Color Button + Palette Popover */
  self->color_btn = gtk_menu_button_new ();
  gtk_widget_add_css_class (self->color_btn, "flat");
  gtk_widget_add_css_class (self->color_btn, "spline-color-button");
  gtk_widget_set_tooltip_text (self->color_btn, "Fill & Stroke Palette (Click = Fill, Right-click = Stroke)");
  self->color_swatch_preview = gtk_drawing_area_new ();
  gtk_drawing_area_set_content_width (GTK_DRAWING_AREA (self->color_swatch_preview), 28);
  gtk_drawing_area_set_content_height (GTK_DRAWING_AREA (self->color_swatch_preview), 26);
  gtk_drawing_area_set_draw_func (GTK_DRAWING_AREA (self->color_swatch_preview), draw_dual_swatch, self, NULL);
  gtk_menu_button_set_child (GTK_MENU_BUTTON (self->color_btn), self->color_swatch_preview);

  self->color_popover = gtk_popover_new ();
  GtkWidget *cbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_set_margin_top (cbox, 8);
  gtk_widget_set_margin_bottom (cbox, 8);
  gtk_widget_set_margin_start (cbox, 8);
  gtk_widget_set_margin_end (cbox, 8);

  GtkWidget *clbl = gtk_label_new ("Click = Fill · Right-click = Stroke");
  gtk_widget_add_css_class (clbl, "spline-dim-label");
  gtk_box_append (GTK_BOX (cbox), clbl);

  GtkWidget *cgrid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (cgrid), 4);
  gtk_grid_set_column_spacing (GTK_GRID (cgrid), 4);

  /* None swatch + 16 Adwaita swatches */
  GtkWidget *nb = gtk_button_new ();
  gtk_widget_add_css_class (nb, "spline-swatch");
  gtk_widget_add_css_class (nb, "spline-swatch-none");
  gtk_widget_set_tooltip_text (nb, "None / Transparent");
  GtkGesture *nl = gtk_gesture_click_new ();
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (nl), 1);
  g_object_set_data (G_OBJECT (nl), "page", self);
  g_signal_connect (nl, "pressed", G_CALLBACK (on_swatch_left_click), NULL);
  gtk_widget_add_controller (nb, GTK_EVENT_CONTROLLER (nl));
  GtkGesture *nr = gtk_gesture_click_new ();
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (nr), 3);
  g_object_set_data (G_OBJECT (nr), "page", self);
  g_signal_connect (nr, "pressed", G_CALLBACK (on_swatch_right_click), NULL);
  gtk_widget_add_controller (nb, GTK_EVENT_CONTROLLER (nr));
  gtk_grid_attach (GTK_GRID (cgrid), nb, 0, 0, 1, 1);

  GString *sw_css = g_string_new ("");
  for (int i = 0; i < SPLINE_N_PALETTE; i++) {
    GtkWidget *sw = gtk_button_new ();
    char cls[32];
    g_snprintf (cls, sizeof (cls), "spline-sw-%d", i);
    gtk_widget_add_css_class (sw, "spline-swatch");
    gtk_widget_add_css_class (sw, cls);
    g_string_append_printf (sw_css, ".%s { background-color: %s; background-image: none; }\n",
                            cls, SPLINE_ADWAITA_PALETTE[i].hex);
    g_autofree char *tip = g_strdup_printf ("%s (%s)", SPLINE_ADWAITA_PALETTE[i].name, SPLINE_ADWAITA_PALETTE[i].hex);
    gtk_widget_set_tooltip_text (sw, tip);

    GtkGesture *gl = gtk_gesture_click_new ();
    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (gl), 1);
    g_object_set_data (G_OBJECT (gl), "page", self);
    g_signal_connect (gl, "pressed", G_CALLBACK (on_swatch_left_click), (gpointer) SPLINE_ADWAITA_PALETTE[i].hex);
    gtk_widget_add_controller (sw, GTK_EVENT_CONTROLLER (gl));

    GtkGesture *gr = gtk_gesture_click_new ();
    gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (gr), 3);
    g_object_set_data (G_OBJECT (gr), "page", self);
    g_signal_connect (gr, "pressed", G_CALLBACK (on_swatch_right_click), (gpointer) SPLINE_ADWAITA_PALETTE[i].hex);
    gtk_widget_add_controller (sw, GTK_EVENT_CONTROLLER (gr));

    int slot = i + 1;
    gtk_grid_attach (GTK_GRID (cgrid), sw, slot % 6, slot / 6, 1, 1);
  }
  g_autoptr (GtkCssProvider) sw_prov = gtk_css_provider_new ();
  gtk_css_provider_load_from_string (sw_prov, sw_css->str);
  GdkDisplay *disp = gdk_display_get_default ();
  if (disp)
    gtk_style_context_add_provider_for_display (disp, GTK_STYLE_PROVIDER (sw_prov), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_string_free (sw_css, TRUE);

  gtk_box_append (GTK_BOX (cbox), cgrid);
  gtk_popover_set_child (GTK_POPOVER (self->color_popover), cbox);
  gtk_menu_button_set_popover (GTK_MENU_BUTTON (self->color_btn), self->color_popover);
  gtk_box_append (GTK_BOX (pill), self->color_btn);

  /* Stroke Width Pill Button */
  self->width_btn = gtk_menu_button_new ();
  gtk_widget_add_css_class (self->width_btn, "flat");
  gtk_menu_button_set_label (GTK_MENU_BUTTON (self->width_btn), "2 px");
  gtk_widget_add_css_class (self->width_btn, "spline-size-button");
  gtk_widget_set_tooltip_text (self->width_btn, "Stroke Width");
  self->width_popover = gtk_popover_new ();
  GtkWidget *wbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_set_margin_top (wbox, 8);
  gtk_widget_set_margin_bottom (wbox, 8);
  gtk_widget_set_margin_start (wbox, 10);
  gtk_widget_set_margin_end (wbox, 10);
  gtk_box_append (GTK_BOX (wbox), gtk_label_new ("Stroke Width (px)"));
  self->width_scale = GTK_SCALE (gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0.5, 32.0, 0.5));
  gtk_widget_set_size_request (GTK_WIDGET (self->width_scale), 160, -1);
  gtk_scale_set_draw_value (self->width_scale, TRUE);
  gtk_range_set_value (GTK_RANGE (self->width_scale), 2.0);
  g_signal_connect (self->width_scale, "value-changed", G_CALLBACK (on_width_scale_changed), self);
  gtk_box_append (GTK_BOX (wbox), GTK_WIDGET (self->width_scale));
  gtk_popover_set_child (GTK_POPOVER (self->width_popover), wbox);
  gtk_menu_button_set_popover (GTK_MENU_BUTTON (self->width_btn), self->width_popover);
  gtk_box_append (GTK_BOX (pill), self->width_btn);

  return pill;
}

static GtkWidget *
build_poly_bar (SplineCanvasPage *self)
{
  GtkWidget *bar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_add_css_class (bar, "spline-osd-pill");
  gtk_widget_add_css_class (bar, "spline-sub-pill");
  gtk_widget_set_halign (bar, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (bar, GTK_ALIGN_END);
  gtk_widget_set_margin_bottom (bar, 68);
  gtk_widget_set_visible (bar, FALSE);

  static const int PRESETS[] = { 3, 4, 5, 6, 8 };
  static const char *const TIPS[] = { "Triangle", "Diamond", "Pentagon", "Hexagon", "Octagon" };
  for (gsize i = 0; i < G_N_ELEMENTS (PRESETS); i++) {
    g_autofree char *lbl = g_strdup_printf ("%d", PRESETS[i]);
    GtkWidget *pb = gtk_button_new_with_label (lbl);
    gtk_widget_add_css_class (pb, "flat");
    gtk_widget_add_css_class (pb, "spline-preset-btn");
    gtk_widget_set_tooltip_text (pb, TIPS[i]);
    g_object_set_data (G_OBJECT (pb), "poly-sides", GINT_TO_POINTER (PRESETS[i]));
    g_object_set_data (G_OBJECT (pb), "from-popover", GINT_TO_POINTER (0));
    g_signal_connect (pb, "clicked", G_CALLBACK (on_poly_preset_clicked), self);
    gtk_box_append (GTK_BOX (bar), pb);
  }

  self->poly_sides_lbl = gtk_label_new ("Sides");
  gtk_widget_add_css_class (self->poly_sides_lbl, "spline-dim-label");
  gtk_box_append (GTK_BOX (bar), self->poly_sides_lbl);

  self->poly_sides_spin = gtk_spin_button_new_with_range (3.0, 24.0, 1.0);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (self->poly_sides_spin), 6.0);
  gtk_widget_set_tooltip_text (self->poly_sides_spin, "Number of Sides / Points (3–24)");
  g_signal_connect (self->poly_sides_spin, "value-changed", G_CALLBACK (on_poly_spin_changed), self);
  gtk_box_append (GTK_BOX (bar), self->poly_sides_spin);

  gtk_box_append (GTK_BOX (bar), gtk_separator_new (GTK_ORIENTATION_VERTICAL));

  self->poly_star_btn = gtk_toggle_button_new_with_label ("Star");
  gtk_widget_add_css_class (self->poly_star_btn, "flat");
  gtk_widget_set_tooltip_text (self->poly_star_btn, "Toggle Star Mode");
  g_signal_connect (self->poly_star_btn, "toggled", G_CALLBACK (on_poly_star_toggled), self);
  gtk_box_append (GTK_BOX (bar), self->poly_star_btn);

  self->poly_inner_lbl = gtk_label_new ("Inner");
  gtk_widget_add_css_class (self->poly_inner_lbl, "spline-dim-label");
  gtk_widget_set_visible (self->poly_inner_lbl, FALSE);
  gtk_box_append (GTK_BOX (bar), self->poly_inner_lbl);

  self->poly_inner_spin = gtk_spin_button_new_with_range (0.15, 0.90, 0.05);
  gtk_spin_button_set_digits (GTK_SPIN_BUTTON (self->poly_inner_spin), 2);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (self->poly_inner_spin), 0.45);
  gtk_widget_set_tooltip_text (self->poly_inner_spin, "Star Inner Radius Ratio");
  gtk_widget_set_visible (self->poly_inner_spin, FALSE);
  g_signal_connect (self->poly_inner_spin, "value-changed", G_CALLBACK (on_poly_inner_changed), self);
  gtk_box_append (GTK_BOX (bar), self->poly_inner_spin);

  return bar;
}

static GtkWidget *
build_text_bar (SplineCanvasPage *self)
{
  GtkWidget *bar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_add_css_class (bar, "spline-osd-pill");
  gtk_widget_add_css_class (bar, "spline-sub-pill");
  gtk_widget_set_halign (bar, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (bar, GTK_ALIGN_END);
  gtk_widget_set_margin_bottom (bar, 68);
  gtk_widget_set_visible (bar, FALSE);

  GtkFontDialog *fd = gtk_font_dialog_new ();
  self->text_font_btn = gtk_font_dialog_button_new (fd);
  gtk_font_dialog_button_set_level (GTK_FONT_DIALOG_BUTTON (self->text_font_btn), GTK_FONT_LEVEL_FAMILY);
  gtk_font_dialog_button_set_use_font (GTK_FONT_DIALOG_BUTTON (self->text_font_btn), FALSE);
  PangoFontDescription *init_desc = pango_font_description_new ();
  pango_font_description_set_family (init_desc, "Cantarell");
  gtk_font_dialog_button_set_font_desc (GTK_FONT_DIALOG_BUTTON (self->text_font_btn), init_desc);
  pango_font_description_free (init_desc);
  gtk_widget_set_tooltip_text (self->text_font_btn, "Font Family");
  g_signal_connect (self->text_font_btn, "notify::font-desc", G_CALLBACK (on_text_font_cb), self);
  gtk_box_append (GTK_BOX (bar), self->text_font_btn);

  self->text_size_spin = gtk_spin_button_new_with_range (6.0, 256.0, 2.0);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (self->text_size_spin), 28.0);
  gtk_widget_set_tooltip_text (self->text_size_spin, "Font Size (px)");
  g_signal_connect (self->text_size_spin, "value-changed", G_CALLBACK (on_text_spin_cb), self);
  gtk_box_append (GTK_BOX (bar), self->text_size_spin);

  self->text_bold_btn = gtk_toggle_button_new ();
  GtkWidget *blbl = gtk_label_new (NULL);
  gtk_label_set_markup (GTK_LABEL (blbl), "<b>B</b>");
  gtk_button_set_child (GTK_BUTTON (self->text_bold_btn), blbl);
  gtk_widget_add_css_class (self->text_bold_btn, "flat");
  gtk_widget_set_tooltip_text (self->text_bold_btn, "Bold");
  g_signal_connect (self->text_bold_btn, "toggled", G_CALLBACK (on_text_btn_cb), self);
  gtk_box_append (GTK_BOX (bar), self->text_bold_btn);

  self->text_italic_btn = gtk_toggle_button_new ();
  GtkWidget *ilbl = gtk_label_new (NULL);
  gtk_label_set_markup (GTK_LABEL (ilbl), "<i>I</i>");
  gtk_button_set_child (GTK_BUTTON (self->text_italic_btn), ilbl);
  gtk_widget_add_css_class (self->text_italic_btn, "flat");
  gtk_widget_set_tooltip_text (self->text_italic_btn, "Italic");
  g_signal_connect (self->text_italic_btn, "toggled", G_CALLBACK (on_text_btn_cb), self);
  gtk_box_append (GTK_BOX (bar), self->text_italic_btn);

  static const char *const ALIGN_ICONS[3] = {
    "format-justify-left-symbolic",
    "format-justify-center-symbolic",
    "format-justify-right-symbolic",
  };
  static const char *const ALIGN_TIPS[3] = { "Align Left", "Align Center", "Align Right" };
  GtkToggleButton *first_align = NULL;
  for (int i = 0; i < 3; i++) {
    GtkWidget *abtn = gtk_toggle_button_new ();
    gtk_button_set_icon_name (GTK_BUTTON (abtn), ALIGN_ICONS[i]);
    gtk_widget_add_css_class (abtn, "flat");
    gtk_widget_set_tooltip_text (abtn, ALIGN_TIPS[i]);
    if (!first_align) {
      first_align = GTK_TOGGLE_BUTTON (abtn);
      gtk_toggle_button_set_active (first_align, TRUE);
    } else {
      gtk_toggle_button_set_group (GTK_TOGGLE_BUTTON (abtn), first_align);
    }
    g_signal_connect (abtn, "toggled", G_CALLBACK (on_text_align_cb), self);
    gtk_box_append (GTK_BOX (bar), abtn);
    self->text_align_btns[i] = abtn;
  }

  gtk_box_append (GTK_BOX (bar), gtk_separator_new (GTK_ORIENTATION_VERTICAL));

  self->text_outline_btn = gtk_toggle_button_new_with_label ("Outline");
  gtk_widget_add_css_class (self->text_outline_btn, "flat");
  gtk_widget_set_tooltip_text (self->text_outline_btn, "Stroke Text Outline");
  g_signal_connect (self->text_outline_btn, "toggled", G_CALLBACK (on_text_btn_cb), self);
  gtk_box_append (GTK_BOX (bar), self->text_outline_btn);

  self->text_bg_fill_btn = gtk_toggle_button_new_with_label ("Fill");
  gtk_widget_add_css_class (self->text_bg_fill_btn, "flat");
  gtk_widget_set_tooltip_text (self->text_bg_fill_btn, "Fill Text");
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (self->text_bg_fill_btn), TRUE);
  g_signal_connect (self->text_bg_fill_btn, "toggled", G_CALLBACK (on_text_btn_cb), self);
  gtk_box_append (GTK_BOX (bar), self->text_bg_fill_btn);

  self->text_edit_btn = gtk_button_new_from_icon_name ("document-edit-symbolic");
  gtk_widget_add_css_class (self->text_edit_btn, "flat");
  gtk_widget_set_tooltip_text (self->text_edit_btn, "Edit Text Content");
  gtk_widget_set_visible (self->text_edit_btn, FALSE);
  g_signal_connect (self->text_edit_btn, "clicked", G_CALLBACK (on_text_edit_btn_clicked), self);
  gtk_box_append (GTK_BOX (bar), self->text_edit_btn);

  return bar;
}

static void
spline_canvas_page_finalize (GObject *object)
{
  SplineCanvasPage *self = SPLINE_CANVAS_PAGE (object);
  g_clear_pointer (&self->doc, spline_document_free);
  G_OBJECT_CLASS (spline_canvas_page_parent_class)->finalize (object);
}

static void
spline_canvas_page_class_init (SplineCanvasPageClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = spline_canvas_page_finalize;
  signals[SIG_STATE_CHANGED] = g_signal_new ("state-changed", G_TYPE_FROM_CLASS (klass),
                                             G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[SIG_ACTION_REQUESTED] = g_signal_new ("action-requested", G_TYPE_FROM_CLASS (klass),
                                                G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
spline_canvas_page_init (SplineCanvasPage *self)
{
  self->last_shape_tool = SPLINE_TOOL_RECT;

  self->toast_overlay = ADW_TOAST_OVERLAY (adw_toast_overlay_new ());
  adw_bin_set_child (ADW_BIN (self), GTK_WIDGET (self->toast_overlay));

  self->split_view = ADW_OVERLAY_SPLIT_VIEW (adw_overlay_split_view_new ());
  adw_overlay_split_view_set_sidebar_position (self->split_view, GTK_PACK_END);
  adw_overlay_split_view_set_min_sidebar_width (self->split_view, 290);
  adw_overlay_split_view_set_max_sidebar_width (self->split_view, 360);
  adw_overlay_split_view_set_show_sidebar (self->split_view, FALSE);
  adw_toast_overlay_set_child (self->toast_overlay, GTK_WIDGET (self->split_view));

  /* Center Stack: Canvas vs Live XML */
  self->center_stack = GTK_STACK (gtk_stack_new ());
  gtk_stack_set_transition_type (self->center_stack, GTK_STACK_TRANSITION_TYPE_CROSSFADE);
  adw_overlay_split_view_set_content (self->split_view, GTK_WIDGET (self->center_stack));

  /* Canvas workspace overlay */
  GtkOverlay *overlay = GTK_OVERLAY (gtk_overlay_new ());
  gtk_widget_add_css_class (GTK_WIDGET (overlay), "spline-workspace");

  self->canvas = spline_canvas_new (NULL);
  g_signal_connect (self->canvas, "document-changed", G_CALLBACK (on_canvas_doc_changed), self);
  g_signal_connect (self->canvas, "selection-changed", G_CALLBACK (on_canvas_sel_changed), self);
  g_signal_connect (self->canvas, "tool-changed", G_CALLBACK (on_canvas_tool_changed), self);
  g_signal_connect (self->canvas, "zoom-changed", G_CALLBACK (on_canvas_zoom_changed), self);
  g_signal_connect (self->canvas, "cursor-moved", G_CALLBACK (on_canvas_cursor_moved), self);
  gtk_overlay_set_child (overlay, GTK_WIDGET (self->canvas));

  self->coords_hud = gtk_label_new ("800 × 600 px");
  gtk_widget_add_css_class (self->coords_hud, "spline-coords-hud");
  gtk_widget_set_halign (self->coords_hud, GTK_ALIGN_START);
  gtk_widget_set_valign (self->coords_hud, GTK_ALIGN_START);
  gtk_widget_set_margin_top (self->coords_hud, 12);
  gtk_widget_set_margin_start (self->coords_hud, 12);
  gtk_widget_set_can_target (self->coords_hud, FALSE);
  gtk_overlay_add_overlay (overlay, self->coords_hud);

  self->osd_pill = build_osd_toolbar (self);
  gtk_overlay_add_overlay (overlay, self->osd_pill);
  self->poly_bar = build_poly_bar (self);
  gtk_overlay_add_overlay (overlay, self->poly_bar);
  self->text_bar = build_text_bar (self);
  gtk_overlay_add_overlay (overlay, self->text_bar);
  gtk_stack_add_named (self->center_stack, GTK_WIDGET (overlay), "canvas");

  /* XML Source editor page */
  GtkWidget *xml_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  self->xml_banner = ADW_BANNER (adw_banner_new (""));
  adw_banner_set_revealed (self->xml_banner, FALSE);
  gtk_box_append (GTK_BOX (xml_box), GTK_WIDGET (self->xml_banner));

  GtkWidget *xbar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_margin_top (xbar, 6);
  gtk_widget_set_margin_bottom (xbar, 6);
  gtk_widget_set_margin_start (xbar, 10);
  gtk_widget_set_margin_end (xbar, 10);
  GtkWidget *xlbl = gtk_label_new ("Live SVG Source");
  gtk_widget_add_css_class (xlbl, "heading");
  gtk_widget_set_hexpand (xlbl, TRUE);
  gtk_label_set_xalign (GTK_LABEL (xlbl), 0.0f);
  gtk_box_append (GTK_BOX (xbar), xlbl);

  GtkWidget *copy_xml = gtk_button_new_with_label ("Copy SVG");
  g_signal_connect (copy_xml, "clicked", G_CALLBACK (on_copy_xml_clicked), self);
  gtk_box_append (GTK_BOX (xbar), copy_xml);

  GtkWidget *apply_xml = gtk_button_new_with_label ("Apply to Canvas");
  gtk_widget_add_css_class (apply_xml, "suggested-action");
  g_signal_connect (apply_xml, "clicked", G_CALLBACK (on_apply_xml_clicked), self);
  gtk_box_append (GTK_BOX (xbar), apply_xml);
  gtk_box_append (GTK_BOX (xml_box), xbar);
  gtk_box_append (GTK_BOX (xml_box), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL));

  GtkWidget *xscroll = gtk_scrolled_window_new ();
  gtk_widget_set_vexpand (xscroll, TRUE);
  self->xml_view = GTK_TEXT_VIEW (gtk_text_view_new ());
  gtk_widget_add_css_class (GTK_WIDGET (self->xml_view), "spline-xml-editor");
  gtk_text_view_set_monospace (self->xml_view, TRUE);
  self->xml_buffer = gtk_text_view_get_buffer (self->xml_view);
  gtk_text_buffer_set_enable_undo (self->xml_buffer, TRUE);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (xscroll), GTK_WIDGET (self->xml_view));
  gtk_box_append (GTK_BOX (xml_box), xscroll);
  gtk_stack_add_named (self->center_stack, xml_box, "xml");

  /* Right Sidebar: Properties + Layers */
  GtkWidget *sbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_add_css_class (sbox, "spline-sidebar");

  AdwViewStack *vs = ADW_VIEW_STACK (adw_view_stack_new ());
  AdwViewSwitcher *vsw = ADW_VIEW_SWITCHER (adw_view_switcher_new ());
  adw_view_switcher_set_stack (vsw, vs);
  adw_view_switcher_set_policy (vsw, ADW_VIEW_SWITCHER_POLICY_WIDE);
  gtk_widget_set_margin_top (GTK_WIDGET (vsw), 6);
  gtk_widget_set_margin_bottom (GTK_WIDGET (vsw), 6);
  gtk_widget_set_margin_start (GTK_WIDGET (vsw), 8);
  gtk_widget_set_margin_end (GTK_WIDGET (vsw), 8);
  gtk_box_append (GTK_BOX (sbox), GTK_WIDGET (vsw));
  gtk_box_append (GTK_BOX (sbox), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL));

  self->inspector = spline_inspector_new (NULL);
  g_signal_connect (self->inspector, "changed", G_CALLBACK (on_inspector_changed), self);
  g_signal_connect (self->inspector, "action-requested", G_CALLBACK (on_inspector_action), self);
  adw_view_stack_add_titled_with_icon (vs, GTK_WIDGET (self->inspector), "props", "Properties", "document-properties-symbolic");

  self->layers_panel = spline_layers_panel_new (NULL);
  g_signal_connect (self->layers_panel, "document-changed", G_CALLBACK (on_layers_doc_changed), self);
  g_signal_connect (self->layers_panel, "selection-changed", G_CALLBACK (on_layers_sel_changed), self);
  adw_view_stack_add_titled_with_icon (vs, GTK_WIDGET (self->layers_panel), "layers", "Layers", "layers-symbolic");

  gtk_box_append (GTK_BOX (sbox), GTK_WIDGET (vs));
  adw_overlay_split_view_set_sidebar (self->split_view, sbox);
}

SplineCanvasPage *
spline_canvas_page_new (SplineDocument *doc)
{
  SplineCanvasPage *self = g_object_new (SPLINE_TYPE_CANVAS_PAGE, NULL);
  spline_canvas_page_set_document (self, doc ? doc : spline_document_new (800.0, 600.0, "transparent"), TRUE);
  return self;
}

SplineCanvas *spline_canvas_page_get_canvas (SplineCanvasPage *self) { return self->canvas; }
SplineDocument *spline_canvas_page_get_document (SplineCanvasPage *self) { return self->doc; }

void
spline_canvas_page_set_document (SplineCanvasPage *self, SplineDocument *doc, gboolean fit)
{
  if (self->doc == doc) return;
  g_clear_pointer (&self->doc, spline_document_free);
  self->doc = doc;
  spline_canvas_set_document (self->canvas, self->doc, fit);
  spline_canvas_page_sync_controls (self);
}

void
spline_canvas_page_set_sidebar_visible (SplineCanvasPage *self, gboolean visible)
{
  adw_overlay_split_view_set_show_sidebar (self->split_view, visible);
}

gboolean
spline_canvas_page_get_sidebar_visible (SplineCanvasPage *self)
{
  return adw_overlay_split_view_get_show_sidebar (self->split_view);
}

static void
sync_sub_bars (SplineCanvasPage *self)
{
  if (!self->canvas || !self->osd_pill) return;
  gboolean osd_vis = gtk_widget_get_visible (self->osd_pill);
  SplineToolId tid = spline_canvas_get_active_tool (self->canvas);
  SplineElement *single = find_single_selected_element (self);

  gboolean show_text = osd_vis && ((tid == SPLINE_TOOL_TEXT) || (single && single->type == SPLINE_ELEM_TEXT));
  gboolean show_poly = osd_vis && !show_text &&
                       ((tid == SPLINE_TOOL_POLYGON) || (tid == SPLINE_TOOL_STAR) ||
                        (single && single->type == SPLINE_ELEM_POLYGON));

  gtk_widget_set_visible (self->text_bar, show_text);
  gtk_widget_set_visible (self->poly_bar, show_poly);

  int pop_sides = (single && single->type == SPLINE_ELEM_POLYGON)
                      ? single->data.poly.sides
                      : ((tid == SPLINE_TOOL_STAR) ? spline_canvas_get_star_points (self->canvas)
                                                   : spline_canvas_get_poly_sides (self->canvas));
  if (self->poly_pop_sides_spin)
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (self->poly_pop_sides_spin), (double) pop_sides);

  if (show_poly) {
    gboolean is_star = (single && single->type == SPLINE_ELEM_POLYGON)
                           ? single->data.poly.is_star
                           : (tid == SPLINE_TOOL_STAR);
    int sides = (single && single->type == SPLINE_ELEM_POLYGON)
                    ? single->data.poly.sides
                    : (is_star ? spline_canvas_get_star_points (self->canvas)
                               : spline_canvas_get_poly_sides (self->canvas));
    double inner = (single && single->type == SPLINE_ELEM_POLYGON)
                       ? single->data.poly.inner_ratio
                       : spline_canvas_get_star_inner (self->canvas);

    gtk_label_set_text (GTK_LABEL (self->poly_sides_lbl), is_star ? "Points" : "Sides");
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (self->poly_sides_spin), (double) sides);
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (self->poly_star_btn), is_star);
    gtk_widget_set_visible (self->poly_inner_lbl, is_star);
    gtk_widget_set_visible (self->poly_inner_spin, is_star);
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (self->poly_inner_spin), inner);
  }

  if (show_text) {
    const char *family = "Cantarell";
    double fsize = 28.0;
    gboolean bold = FALSE, italic = FALSE, outline = FALSE, fill = TRUE;
    SplineTextAlign align = SPLINE_TEXT_LEFT;

    if (single && single->type == SPLINE_ELEM_TEXT) {
      family = single->data.text.font_family ? single->data.text.font_family : "Cantarell";
      fsize = single->data.text.font_size;
      bold = single->data.text.bold;
      italic = single->data.text.italic;
      align = single->data.text.align;
      outline = single->style.stroke.enabled;
      fill = (single->style.fill.kind != SPLINE_FILL_NONE);
    } else {
      spline_canvas_get_text_defaults (self->canvas, &family, &fsize, &bold, &italic, &align, &outline, &fill);
      if (!family) family = "Cantarell";
    }

    PangoFontDescription *cur_desc = gtk_font_dialog_button_get_font_desc (GTK_FONT_DIALOG_BUTTON (self->text_font_btn));
    const char *cur_fam = cur_desc ? pango_font_description_get_family (cur_desc) : NULL;
    if (g_strcmp0 (cur_fam, family) != 0) {
      PangoFontDescription *nd = pango_font_description_new ();
      pango_font_description_set_family (nd, family);
      gtk_font_dialog_button_set_font_desc (GTK_FONT_DIALOG_BUTTON (self->text_font_btn), nd);
      pango_font_description_free (nd);
    }
    gtk_spin_button_set_value (GTK_SPIN_BUTTON (self->text_size_spin), fsize);
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (self->text_bold_btn), bold);
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (self->text_italic_btn), italic);
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (self->text_align_btns[CLAMP ((int) align, 0, 2)]), TRUE);
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (self->text_outline_btn), outline);
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (self->text_bg_fill_btn), fill);
    gtk_widget_set_visible (self->text_edit_btn, single && single->type == SPLINE_ELEM_TEXT);
  }
}

void
spline_canvas_page_set_osd_visible (SplineCanvasPage *self, gboolean visible)
{
  if (self->osd_pill)
    gtk_widget_set_visible (self->osd_pill, visible);
  self->syncing = TRUE;
  sync_sub_bars (self);
  self->syncing = FALSE;
}

gboolean
spline_canvas_page_get_osd_visible (SplineCanvasPage *self)
{
  return self->osd_pill ? gtk_widget_get_visible (self->osd_pill) : TRUE;
}

void
spline_canvas_page_set_xml_mode (SplineCanvasPage *self, gboolean xml_mode)
{
  self->xml_mode = xml_mode;
  if (xml_mode && self->doc) {
    adw_banner_set_revealed (self->xml_banner, FALSE);
    g_autofree char *xml = spline_io_export_svg (self->doc);
    gtk_text_buffer_begin_irreversible_action (self->xml_buffer);
    gtk_text_buffer_set_text (self->xml_buffer, xml, -1);
    gtk_text_buffer_end_irreversible_action (self->xml_buffer);
    gtk_stack_set_visible_child_name (self->center_stack, "xml");
    gtk_widget_grab_focus (GTK_WIDGET (self->xml_view));
  } else {
    gtk_stack_set_visible_child_name (self->center_stack, "canvas");
    gtk_widget_grab_focus (GTK_WIDGET (self->canvas));
  }
}

gboolean
spline_canvas_page_get_xml_mode (SplineCanvasPage *self)
{
  return self->xml_mode;
}

GtkTextView *
spline_canvas_page_get_xml_view (SplineCanvasPage *self)
{
  return self->xml_view;
}

void
spline_canvas_page_sync_controls (SplineCanvasPage *self)
{
  if (!self->doc) return;
  self->syncing = TRUE;

  GHashTable *sel = spline_canvas_get_selection (self->canvas);
  spline_inspector_refresh (self->inspector, self->doc, sel);
  spline_layers_panel_refresh (self->layers_panel, self->doc, sel);
  update_coords_hud (self);

  SplineToolId tid = spline_canvas_get_active_tool (self->canvas);
  for (int i = 0; i < SPLINE_TOOL_COUNT; i++) {
    if (self->tool_btns[i])
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (self->tool_btns[i]), (SplineToolId) i == tid);
  }
  if (is_shape_tool (tid)) {
    self->last_shape_tool = tid;
    gtk_widget_add_css_class (self->shapes_btn, "spline-tool-active");
    gtk_image_set_from_icon_name (GTK_IMAGE (self->shapes_btn_icon),
                                  spline_canvas_get_tool_spec (tid)->icon_name);
    for (int i = 0; i < 6; i++)
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (self->shape_tiles[i]), SHAPE_TOOL_IDS[i] == tid);
  } else {
    gtk_widget_remove_css_class (self->shapes_btn, "spline-tool-active");
    gtk_image_set_from_icon_name (GTK_IMAGE (self->shapes_btn_icon),
                                  spline_canvas_get_tool_spec (self->last_shape_tool)->icon_name);
  }

  gtk_widget_set_sensitive (self->undo_btn, spline_document_can_undo (self->doc));
  gtk_widget_set_sensitive (self->redo_btn, spline_document_can_redo (self->doc));

  double sw = self->doc->default_style.stroke.width;
  if (sel && g_hash_table_size (sel) > 0) {
    GHashTableIter it; gpointer k;
    g_hash_table_iter_init (&it, sel);
    if (g_hash_table_iter_next (&it, &k, NULL)) {
      const SplineElement *el = spline_document_find_element (self->doc, (const char *) k);
      if (el) sw = el->style.stroke.width;
    }
  }
  g_autofree char *sw_lbl = g_strdup_printf ("%.0f px", sw);
  gtk_menu_button_set_label (GTK_MENU_BUTTON (self->width_btn), sw_lbl);
  gtk_range_set_value (GTK_RANGE (self->width_scale), sw);

  gtk_widget_queue_draw (self->color_swatch_preview);
  sync_sub_bars (self);
  self->syncing = FALSE;
}

void
spline_canvas_page_toast (SplineCanvasPage *self, const char *msg)
{
  adw_toast_overlay_add_toast (self->toast_overlay, adw_toast_new (msg));
}

char *
spline_canvas_page_dup_title (SplineCanvasPage *self)
{
  if (!self->doc) return g_strdup ("Untitled.svg");
  GFile *f = spline_document_get_file (self->doc);
  g_autofree char *base = f ? g_file_get_basename (f) : g_strdup ("Untitled.svg");
  return g_strdup_printf ("%s%s", base, self->doc->modified ? " •" : "");
}

char *
spline_canvas_page_dup_subtitle (SplineCanvasPage *self)
{
  if (!self->doc) return g_strdup ("");
  int pct = (int) lround (spline_canvas_get_zoom (self->canvas) * 100.0);
  return g_strdup_printf ("%.0f × %.0f px · %d%%", self->doc->width, self->doc->height, pct);
}
