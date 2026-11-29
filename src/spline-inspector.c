#include "spline-inspector.h"

#include "spline-geometry.h"

enum {
  SIG_CHANGED,
  SIG_ACTION,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _SplineInspector {
  AdwBin parent_instance;

  SplineDocument *doc;
  GHashTable *selection; /* unowned keys, copied strings */
  gboolean updating;
  gboolean aspect_locked;

  GtkWidget *sel_box;
  GtkWidget *canvas_box;

  /* Transform */
  AdwSpinRow *x_row, *y_row, *w_row, *h_row, *rot_row;
  /* Fill */
  AdwComboRow *fill_kind;
  AdwActionRow *fill_color_row, *grad_stops_row;
  GtkColorDialogButton *fill_color_btn, *grad_c1_btn, *grad_c2_btn;
  GtkEntry *fill_hex_entry;
  AdwSpinRow *grad_angle_row;
  /* Stroke */
  AdwSwitchRow *stroke_enabled;
  GtkColorDialogButton *stroke_color_btn;
  AdwSpinRow *stroke_width;
  AdwComboRow *stroke_dash, *stroke_cap, *marker_start, *marker_end;
  /* Opacity */
  GtkScale *opacity_scale;
  /* Shape */
  AdwPreferencesGroup *shape_group;
  AdwSpinRow *rect_rx_row, *poly_sides_row, *poly_inner_row, *text_size_row;
  AdwSwitchRow *poly_star_row;
  AdwEntryRow *text_content_row;
  AdwActionRow *text_font_row;
  GtkFontDialogButton *text_font_btn;
  AdwActionRow *text_style_row, *path_actions_row, *to_path_row;
  GtkToggleButton *bold_btn, *italic_btn, *align_btns[3];

  /* Canvas / Defaults */
  GtkColorDialogButton *def_fill_btn, *def_stroke_btn;
  AdwSpinRow *def_sw_row, *cw_row, *ch_row, *grid_size_row;
  AdwComboRow *bg_combo;
  AdwSwitchRow *grid_show_row, *grid_snap_row, *obj_snap_row;
};

G_DEFINE_FINAL_TYPE (SplineInspector, spline_inspector, ADW_TYPE_BIN)

static GdkRGBA
col_to_rgba (SplineColor c)
{
  return (GdkRGBA) { (float) c.r, (float) c.g, (float) c.b, (float) c.a };
}

static SplineColor
rgba_to_col (const GdkRGBA *r)
{
  return (SplineColor) { r->red, r->green, r->blue, r->alpha };
}

static GPtrArray *
selected_elements (SplineInspector *self)
{
  GPtrArray *arr = g_ptr_array_new ();
  if (!self->doc || !self->selection) return arr;
  GHashTableIter it; gpointer k;
  g_hash_table_iter_init (&it, self->selection);
  while (g_hash_table_iter_next (&it, &k, NULL)) {
    SplineElement *el = spline_document_find_element (self->doc, (const char *) k);
    if (el) g_ptr_array_add (arr, el);
  }
  return arr;
}

static void
on_pos_edited (GObject *obj G_GNUC_UNUSED, GParamSpec *pspec G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  g_autoptr (GPtrArray) elems = selected_elements (self);
  if (elems->len == 0) return;

  SplineRect bb = spline_element_world_bbox (g_ptr_array_index (elems, 0), NULL);
  for (guint i = 1; i < elems->len; i++)
    bb = spline_rect_union (bb, spline_element_world_bbox (g_ptr_array_index (elems, i), NULL));

  double dx = adw_spin_row_get_value (self->x_row) - bb.x;
  double dy = adw_spin_row_get_value (self->y_row) - bb.y;
  if (fabs (dx) > 1e-4 || fabs (dy) > 1e-4) {
    spline_document_push_undo (self->doc, "Move", "insp-pos");
    for (guint i = 0; i < elems->len; i++)
      spline_element_translate (g_ptr_array_index (elems, i), dx, dy);
    self->doc->modified = TRUE;
    g_signal_emit (self, signals[SIG_CHANGED], 0);
  }
}

static void
on_size_edited (GObject *obj, GParamSpec *pspec G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  g_autoptr (GPtrArray) elems = selected_elements (self);
  if (elems->len != 1) return;
  SplineElement *el = g_ptr_array_index (elems, 0);
  SplineRect old = spline_element_local_bbox (el);
  double nw = MAX (1.0, adw_spin_row_get_value (self->w_row));
  double nh = MAX (1.0, adw_spin_row_get_value (self->h_row));
  if (self->aspect_locked && old.w > 1e-3 && old.h > 1e-3) {
    double asp = old.w / old.h;
    if ((gpointer) obj == (gpointer) self->w_row) nh = MAX (1.0, nw / asp);
    else nw = MAX (1.0, nh * asp);
    self->updating = TRUE;
    adw_spin_row_set_value (self->w_row, nw);
    adw_spin_row_set_value (self->h_row, nh);
    self->updating = FALSE;
  }
  spline_document_push_undo (self->doc, "Resize", "insp-size");
  spline_element_resize_to_bbox (el, (SplineRect) { old.x, old.y, nw, nh });
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_rot_edited (GObject *obj G_GNUC_UNUSED, GParamSpec *pspec G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  g_autoptr (GPtrArray) elems = selected_elements (self);
  if (elems->len == 0) return;
  spline_document_push_undo (self->doc, "Rotate", "insp-rot");
  double v = adw_spin_row_get_value (self->rot_row);
  for (guint i = 0; i < elems->len; i++)
    ((SplineElement *) g_ptr_array_index (elems, i))->rotation = v;
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_flip_clicked (GtkButton *btn G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = g_object_get_data (G_OBJECT (btn), "insp");
  char axis = GPOINTER_TO_INT (user_data);
  g_autoptr (GPtrArray) elems = selected_elements (self);
  if (elems->len == 0) return;
  spline_document_push_undo (self->doc, "Flip", NULL);
  for (guint i = 0; i < elems->len; i++) {
    SplineElement *el = g_ptr_array_index (elems, i);
    if (axis == 'x') el->flip_x = !el->flip_x;
    else el->flip_y = !el->flip_y;
  }
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_fill_kind_changed (GObject *obj G_GNUC_UNUSED, GParamSpec *pspec G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  guint idx = adw_combo_row_get_selected (self->fill_kind);
  static const SplineFillKind map[4] = {
    SPLINE_FILL_SOLID, SPLINE_FILL_NONE, SPLINE_FILL_LINEAR, SPLINE_FILL_RADIAL
  };
  SplineFillKind kind = map[MIN (idx, 3u)];
  spline_document_push_undo (self->doc, "Change Fill", NULL);
  g_autoptr (GPtrArray) elems = selected_elements (self);
  for (guint i = 0; i < elems->len; i++) {
    SplineElement *el = g_ptr_array_index (elems, i);
    el->style.fill.kind = kind;
  }
  self->doc->default_style.fill.kind = kind;
  self->doc->modified = TRUE;
  spline_inspector_refresh (self, self->doc, self->selection);
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_fill_color_changed (GObject *obj G_GNUC_UNUSED, GParamSpec *pspec G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  SplineColor c = rgba_to_col (gtk_color_dialog_button_get_rgba (self->fill_color_btn));
  spline_document_push_undo (self->doc, "Fill Color", "fill-col");
  g_autoptr (GPtrArray) elems = selected_elements (self);
  for (guint i = 0; i < elems->len; i++) {
    SplineElement *el = g_ptr_array_index (elems, i);
    el->style.fill.kind = SPLINE_FILL_SOLID;
    el->style.fill.color = c;
  }
  self->doc->default_style.fill.color = c;
  char hex[16]; spline_color_to_hex (c, FALSE, hex, sizeof (hex));
  self->updating = TRUE;
  gtk_editable_set_text (GTK_EDITABLE (self->fill_hex_entry), hex);
  self->updating = FALSE;
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_fill_hex_entered (GtkEntry *entry, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  SplineColor c;
  if (!spline_color_from_svg (gtk_editable_get_text (GTK_EDITABLE (entry)), &c)) return;
  spline_document_push_undo (self->doc, "Fill Color", NULL);
  g_autoptr (GPtrArray) elems = selected_elements (self);
  for (guint i = 0; i < elems->len; i++) {
    SplineElement *el = g_ptr_array_index (elems, i);
    el->style.fill.kind = SPLINE_FILL_SOLID;
    el->style.fill.color = c;
  }
  self->doc->default_style.fill.color = c;
  self->doc->modified = TRUE;
  spline_inspector_refresh (self, self->doc, self->selection);
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_grad_changed (GObject *obj G_GNUC_UNUSED, GParamSpec *pspec G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  SplineColor c1 = rgba_to_col (gtk_color_dialog_button_get_rgba (self->grad_c1_btn));
  SplineColor c2 = rgba_to_col (gtk_color_dialog_button_get_rgba (self->grad_c2_btn));
  spline_document_push_undo (self->doc, "Gradient Colors", "grad-col");
  g_autoptr (GPtrArray) elems = selected_elements (self);
  for (guint i = 0; i < elems->len; i++) {
    SplineElement *el = g_ptr_array_index (elems, i);
    GArray *stops = (el->style.fill.kind == SPLINE_FILL_RADIAL)
                        ? el->style.fill.radial.stops
                        : el->style.fill.linear.stops;
    if (stops && stops->len >= 2) {
      g_array_index (stops, SplineGradStop, 0).color = c1;
      g_array_index (stops, SplineGradStop, stops->len - 1).color = c2;
    }
  }
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_grad_angle_changed (GObject *obj G_GNUC_UNUSED, GParamSpec *pspec G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  double ang = adw_spin_row_get_value (self->grad_angle_row);
  spline_document_push_undo (self->doc, "Gradient Angle", "grad-ang");
  g_autoptr (GPtrArray) elems = selected_elements (self);
  for (guint i = 0; i < elems->len; i++) {
    SplineElement *el = g_ptr_array_index (elems, i);
    el->style.fill.linear.angle = ang;
  }
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_stroke_edited (GObject *obj G_GNUC_UNUSED, GParamSpec *pspec G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  gboolean en = adw_switch_row_get_active (self->stroke_enabled);
  SplineColor sc = rgba_to_col (gtk_color_dialog_button_get_rgba (self->stroke_color_btn));
  double sw = adw_spin_row_get_value (self->stroke_width);
  SplineDashPreset dash = (SplineDashPreset) adw_combo_row_get_selected (self->stroke_dash);
  static const SplineLineCap cap_map[3] = { SPLINE_CAP_ROUND, SPLINE_CAP_BUTT, SPLINE_CAP_SQUARE };
  SplineLineCap cap = cap_map[MIN (adw_combo_row_get_selected (self->stroke_cap), 2u)];
  SplineMarkerType ms = (SplineMarkerType) adw_combo_row_get_selected (self->marker_start);
  SplineMarkerType me = (SplineMarkerType) adw_combo_row_get_selected (self->marker_end);

  spline_document_push_undo (self->doc, "Stroke Style", "stroke-edit");
  g_autoptr (GPtrArray) elems = selected_elements (self);
  for (guint i = 0; i < elems->len; i++) {
    SplineElement *el = g_ptr_array_index (elems, i);
    el->style.stroke.enabled = en;
    el->style.stroke.color = sc;
    el->style.stroke.width = sw;
    el->style.stroke.dash_preset = dash;
    el->style.stroke.linecap = cap;
    el->style.stroke.marker_start = ms;
    el->style.stroke.marker_end = me;
  }
  self->doc->default_style.stroke.enabled = en;
  self->doc->default_style.stroke.color = sc;
  self->doc->default_style.stroke.width = sw;
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_opacity_changed (GtkRange *range, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  double val = CLAMP (gtk_range_get_value (range) / 100.0, 0.0, 1.0);
  spline_document_push_undo (self->doc, "Opacity", "opacity");
  g_autoptr (GPtrArray) elems = selected_elements (self);
  for (guint i = 0; i < elems->len; i++)
    ((SplineElement *) g_ptr_array_index (elems, i))->style.opacity = val;
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_shape_edited (GObject *obj G_GNUC_UNUSED, GParamSpec *pspec G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  g_autoptr (GPtrArray) elems = selected_elements (self);
  if (elems->len != 1) return;
  SplineElement *el = g_ptr_array_index (elems, 0);
  spline_document_push_undo (self->doc, "Edit Shape", "shape-edit");
  if (el->type == SPLINE_ELEM_RECT) {
    el->data.rect.rx = el->data.rect.ry = adw_spin_row_get_value (self->rect_rx_row);
  } else if (el->type == SPLINE_ELEM_POLYGON) {
    el->data.poly.sides = (int) adw_spin_row_get_value (self->poly_sides_row);
    el->data.poly.is_star = adw_switch_row_get_active (self->poly_star_row);
    el->data.poly.inner_ratio = adw_spin_row_get_value (self->poly_inner_row);
    gtk_widget_set_visible (GTK_WIDGET (self->poly_inner_row), el->data.poly.is_star);
  }
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_text_edited (gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating) return;
  g_autoptr (GPtrArray) elems = selected_elements (self);
  if (elems->len != 1) return;
  SplineElement *el = g_ptr_array_index (elems, 0);
  if (el->type != SPLINE_ELEM_TEXT) return;
  spline_document_push_undo (self->doc, "Edit Text", "text-edit");
  const char *txt = gtk_editable_get_text (GTK_EDITABLE (self->text_content_row));
  g_free (el->data.text.text);
  el->data.text.text = g_strdup (txt && *txt ? txt : "Text");
  PangoFontDescription *desc = gtk_font_dialog_button_get_font_desc (self->text_font_btn);
  const char *family = (desc && pango_font_description_get_family (desc))
                           ? pango_font_description_get_family (desc)
                           : "Cantarell";
  g_free (el->data.text.font_family);
  el->data.text.font_family = g_strdup (family);
  el->data.text.font_size = adw_spin_row_get_value (self->text_size_row);
  el->data.text.bold = gtk_toggle_button_get_active (self->bold_btn);
  el->data.text.italic = gtk_toggle_button_get_active (self->italic_btn);
  for (int i = 0; i < 3; i++) {
    if (gtk_toggle_button_get_active (self->align_btns[i])) {
      el->data.text.align = (SplineTextAlign) i;
      break;
    }
  }
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void on_text_changed_cb (GtkEditable *e G_GNUC_UNUSED, gpointer d) { on_text_edited (d); }
static void on_text_prop_cb (GObject *o G_GNUC_UNUSED, GParamSpec *p G_GNUC_UNUSED, gpointer d) { on_text_edited (d); }
static void on_text_toggled_cb (GtkToggleButton *b G_GNUC_UNUSED, gpointer d) { on_text_edited (d); }
static void on_text_align_toggled_cb (GtkToggleButton *b, gpointer d)
{
  if (gtk_toggle_button_get_active (b))
    on_text_edited (d);
}

static void
on_toggle_path_closed (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  g_autoptr (GPtrArray) elems = selected_elements (self);
  if (elems->len != 1) return;
  SplineElement *el = g_ptr_array_index (elems, 0);
  if (el->type != SPLINE_ELEM_PATH) return;
  spline_document_push_undo (self->doc, "Toggle Path Closed", NULL);
  for (guint i = 0; i < el->data.path.subpaths->len; i++) {
    SplineSubPath *sp = g_ptr_array_index (el->data.path.subpaths, i);
    sp->closed = !sp->closed;
  }
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_smooth_path (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  g_autoptr (GPtrArray) elems = selected_elements (self);
  if (elems->len != 1) return;
  SplineElement *el = g_ptr_array_index (elems, 0);
  if (el->type != SPLINE_ELEM_PATH) return;
  spline_document_push_undo (self->doc, "Smooth Path", NULL);
  for (guint i = 0; i < el->data.path.subpaths->len; i++) {
    SplineSubPath *sp = g_ptr_array_index (el->data.path.subpaths, i);
    if (sp->nodes->len < 3) continue;
    g_autoptr (GArray) pts = g_array_new (FALSE, FALSE, sizeof (SplinePoint));
    for (guint k = 0; k < sp->nodes->len; k++) {
      SplinePathNode nd = g_array_index (sp->nodes, SplinePathNode, k);
      SplinePoint p = { nd.x, nd.y };
      g_array_append_val (pts, p);
    }
    g_autoptr (GArray) simp = spline_rdp_simplify ((const SplinePoint *) pts->data, pts->len, 3.0);
    g_autoptr (GArray) fit = spline_fit_smooth_bezier ((const SplinePoint *) simp->data, simp->len, 0.2);
    g_array_set_size (sp->nodes, 0);
    g_array_append_vals (sp->nodes, fit->data, fit->len);
  }
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_default_style_edited (GObject *o G_GNUC_UNUSED, GParamSpec *p G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating || !self->doc) return;
  self->doc->default_style.fill.color = rgba_to_col (gtk_color_dialog_button_get_rgba (self->def_fill_btn));
  self->doc->default_style.stroke.color = rgba_to_col (gtk_color_dialog_button_get_rgba (self->def_stroke_btn));
  self->doc->default_style.stroke.width = adw_spin_row_get_value (self->def_sw_row);
}

static void
on_canvas_props_edited (GObject *o G_GNUC_UNUSED, GParamSpec *p G_GNUC_UNUSED, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  if (self->updating || !self->doc) return;
  spline_document_push_undo (self->doc, "Canvas Settings", "canvas-props");
  self->doc->width = adw_spin_row_get_value (self->cw_row);
  self->doc->height = adw_spin_row_get_value (self->ch_row);
  static const char *bgs[4] = { "transparent", "#ffffff", "#f6f5f4", "#241f31" };
  guint bgi = MIN (adw_combo_row_get_selected (self->bg_combo), 3u);
  g_free (self->doc->background);
  self->doc->background = g_strdup (bgs[bgi]);
  self->doc->show_grid = adw_switch_row_get_active (self->grid_show_row);
  self->doc->snap_to_grid = adw_switch_row_get_active (self->grid_snap_row);
  self->doc->snap_to_objects = adw_switch_row_get_active (self->obj_snap_row);
  self->doc->grid_size = adw_spin_row_get_value (self->grid_size_row);
  self->doc->modified = TRUE;
  g_signal_emit (self, signals[SIG_CHANGED], 0);
}

static void
on_named_action_btn (GtkButton *btn, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  const char *act = g_object_get_data (G_OBJECT (btn), "act");
  if (act) g_signal_emit (self, signals[SIG_ACTION], 0, act);
}

static void
spline_inspector_finalize (GObject *object)
{
  SplineInspector *self = SPLINE_INSPECTOR (object);
  g_clear_pointer (&self->selection, g_hash_table_unref);
  G_OBJECT_CLASS (spline_inspector_parent_class)->finalize (object);
}

static void
spline_inspector_class_init (SplineInspectorClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = spline_inspector_finalize;
  signals[SIG_CHANGED] = g_signal_new ("changed", G_TYPE_FROM_CLASS (klass),
                                       G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[SIG_ACTION] = g_signal_new ("action-requested", G_TYPE_FROM_CLASS (klass),
                                      G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
on_aspect_lock_toggled (GtkToggleButton *btn, gpointer user_data)
{
  SplineInspector *self = SPLINE_INSPECTOR (user_data);
  self->aspect_locked = gtk_toggle_button_get_active (btn);
}

static GtkWidget *
make_action_btn (SplineInspector *self, const char *label, const char *icon, const char *tip, const char *act)
{
  GtkWidget *b = icon ? gtk_button_new_from_icon_name (icon) : gtk_button_new_with_label (label);
  gtk_widget_add_css_class (b, "spline-compact-btn");
  if (tip) gtk_widget_set_tooltip_text (b, tip);
  g_object_set_data_full (G_OBJECT (b), "act", g_strdup (act), g_free);
  g_signal_connect (b, "clicked", G_CALLBACK (on_named_action_btn), self);
  return b;
}

static void
spline_inspector_init (SplineInspector *self)
{
  GtkWidget *scroll = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  adw_bin_set_child (ADW_BIN (self), scroll);
  self->selection = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  GtkWidget *root = gtk_box_new (GTK_ORIENTATION_VERTICAL, 14);
  gtk_widget_add_css_class (root, "spline-inspector-box");
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), root);

  /* Selection groups */
  self->sel_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 14);
  gtk_box_append (GTK_BOX (root), self->sel_box);

  AdwPreferencesGroup *tf_grp = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (tf_grp, "Transform");
  self->x_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (-9999, 9999, 1));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->x_row), "X");
  adw_spin_row_set_digits (self->x_row, 1);
  g_signal_connect (self->x_row, "notify::value", G_CALLBACK (on_pos_edited), self);
  adw_preferences_group_add (tf_grp, GTK_WIDGET (self->x_row));

  self->y_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (-9999, 9999, 1));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->y_row), "Y");
  adw_spin_row_set_digits (self->y_row, 1);
  g_signal_connect (self->y_row, "notify::value", G_CALLBACK (on_pos_edited), self);
  adw_preferences_group_add (tf_grp, GTK_WIDGET (self->y_row));

  self->w_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (1, 9999, 1));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->w_row), "Width");
  adw_spin_row_set_digits (self->w_row, 1);
  g_signal_connect (self->w_row, "notify::value", G_CALLBACK (on_size_edited), self);
  adw_preferences_group_add (tf_grp, GTK_WIDGET (self->w_row));

  self->h_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (1, 9999, 1));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->h_row), "Height");
  adw_spin_row_set_digits (self->h_row, 1);
  g_signal_connect (self->h_row, "notify::value", G_CALLBACK (on_size_edited), self);
  adw_preferences_group_add (tf_grp, GTK_WIDGET (self->h_row));

  self->rot_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (-360, 360, 5));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->rot_row), "Rotation (°)");
  adw_spin_row_set_digits (self->rot_row, 1);
  g_signal_connect (self->rot_row, "notify::value", G_CALLBACK (on_rot_edited), self);
  adw_preferences_group_add (tf_grp, GTK_WIDGET (self->rot_row));

  AdwActionRow *flip_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (flip_row), "Aspect &amp; Flip");
  GtkWidget *fbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_set_valign (fbox, GTK_ALIGN_CENTER);
  GtkWidget *lock_btn = gtk_toggle_button_new_with_label ("Lock W/H");
  g_signal_connect (lock_btn, "toggled", G_CALLBACK (on_aspect_lock_toggled), self);
  GtkWidget *fh = gtk_button_new_from_icon_name ("object-flip-horizontal-symbolic");
  gtk_widget_set_tooltip_text (fh, "Flip Horizontal");
  g_object_set_data (G_OBJECT (fh), "insp", self);
  g_signal_connect (fh, "clicked", G_CALLBACK (on_flip_clicked), GINT_TO_POINTER ('x'));
  GtkWidget *fv = gtk_button_new_from_icon_name ("object-flip-vertical-symbolic");
  gtk_widget_set_tooltip_text (fv, "Flip Vertical");
  g_object_set_data (G_OBJECT (fv), "insp", self);
  g_signal_connect (fv, "clicked", G_CALLBACK (on_flip_clicked), GINT_TO_POINTER ('y'));
  gtk_box_append (GTK_BOX (fbox), lock_btn);
  gtk_box_append (GTK_BOX (fbox), fh);
  gtk_box_append (GTK_BOX (fbox), fv);
  adw_action_row_add_suffix (flip_row, fbox);
  adw_preferences_group_add (tf_grp, GTK_WIDGET (flip_row));
  gtk_box_append (GTK_BOX (self->sel_box), GTK_WIDGET (tf_grp));

  /* Fill */
  AdwPreferencesGroup *fill_grp = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (fill_grp, "Fill");
  self->fill_kind = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->fill_kind), "Type");
  const char *fkinds[] = { "Solid", "None", "Linear Gradient", "Radial Gradient", NULL };
  adw_combo_row_set_model (self->fill_kind, G_LIST_MODEL (gtk_string_list_new (fkinds)));
  g_signal_connect (self->fill_kind, "notify::selected", G_CALLBACK (on_fill_kind_changed), self);
  adw_preferences_group_add (fill_grp, GTK_WIDGET (self->fill_kind));

  self->fill_color_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->fill_color_row), "Color");
  GtkWidget *fcbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_valign (fcbox, GTK_ALIGN_CENTER);
  self->fill_hex_entry = GTK_ENTRY (gtk_entry_new ());
  gtk_editable_set_width_chars (GTK_EDITABLE (self->fill_hex_entry), 8);
  g_signal_connect (self->fill_hex_entry, "activate", G_CALLBACK (on_fill_hex_entered), self);
  self->fill_color_btn = GTK_COLOR_DIALOG_BUTTON (gtk_color_dialog_button_new (gtk_color_dialog_new ()));
  g_signal_connect (self->fill_color_btn, "notify::rgba", G_CALLBACK (on_fill_color_changed), self);
  gtk_box_append (GTK_BOX (fcbox), GTK_WIDGET (self->fill_hex_entry));
  gtk_box_append (GTK_BOX (fcbox), GTK_WIDGET (self->fill_color_btn));
  adw_action_row_add_suffix (self->fill_color_row, fcbox);
  adw_preferences_group_add (fill_grp, GTK_WIDGET (self->fill_color_row));

  self->grad_stops_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->grad_stops_row), "Gradient Stops");
  GtkWidget *gbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_valign (gbox, GTK_ALIGN_CENTER);
  self->grad_c1_btn = GTK_COLOR_DIALOG_BUTTON (gtk_color_dialog_button_new (gtk_color_dialog_new ()));
  g_signal_connect (self->grad_c1_btn, "notify::rgba", G_CALLBACK (on_grad_changed), self);
  self->grad_c2_btn = GTK_COLOR_DIALOG_BUTTON (gtk_color_dialog_button_new (gtk_color_dialog_new ()));
  g_signal_connect (self->grad_c2_btn, "notify::rgba", G_CALLBACK (on_grad_changed), self);
  gtk_box_append (GTK_BOX (gbox), GTK_WIDGET (self->grad_c1_btn));
  gtk_box_append (GTK_BOX (gbox), GTK_WIDGET (self->grad_c2_btn));
  adw_action_row_add_suffix (self->grad_stops_row, gbox);
  adw_preferences_group_add (fill_grp, GTK_WIDGET (self->grad_stops_row));

  self->grad_angle_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (0, 360, 15));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->grad_angle_row), "Gradient Angle (°)");
  g_signal_connect (self->grad_angle_row, "notify::value", G_CALLBACK (on_grad_angle_changed), self);
  adw_preferences_group_add (fill_grp, GTK_WIDGET (self->grad_angle_row));
  gtk_box_append (GTK_BOX (self->sel_box), GTK_WIDGET (fill_grp));

  /* Stroke */
  AdwPreferencesGroup *sk_grp = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (sk_grp, "Stroke");
  self->stroke_enabled = ADW_SWITCH_ROW (adw_switch_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->stroke_enabled), "Enable Stroke");
  g_signal_connect (self->stroke_enabled, "notify::active", G_CALLBACK (on_stroke_edited), self);
  adw_preferences_group_add (sk_grp, GTK_WIDGET (self->stroke_enabled));

  AdwActionRow *sc_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (sc_row), "Stroke Color");
  self->stroke_color_btn = GTK_COLOR_DIALOG_BUTTON (gtk_color_dialog_button_new (gtk_color_dialog_new ()));
  gtk_widget_set_valign (GTK_WIDGET (self->stroke_color_btn), GTK_ALIGN_CENTER);
  g_signal_connect (self->stroke_color_btn, "notify::rgba", G_CALLBACK (on_stroke_edited), self);
  adw_action_row_add_suffix (sc_row, GTK_WIDGET (self->stroke_color_btn));
  adw_preferences_group_add (sk_grp, GTK_WIDGET (sc_row));

  self->stroke_width = ADW_SPIN_ROW (adw_spin_row_new_with_range (0.5, 64.0, 0.5));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->stroke_width), "Width (px)");
  adw_spin_row_set_digits (self->stroke_width, 1);
  g_signal_connect (self->stroke_width, "notify::value", G_CALLBACK (on_stroke_edited), self);
  adw_preferences_group_add (sk_grp, GTK_WIDGET (self->stroke_width));

  const char *dashes[] = { "Solid", "Dashed", "Dotted", "Dash-Dot", NULL };
  self->stroke_dash = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->stroke_dash), "Dash Pattern");
  adw_combo_row_set_model (self->stroke_dash, G_LIST_MODEL (gtk_string_list_new (dashes)));
  g_signal_connect (self->stroke_dash, "notify::selected", G_CALLBACK (on_stroke_edited), self);
  adw_preferences_group_add (sk_grp, GTK_WIDGET (self->stroke_dash));

  const char *caps[] = { "Round", "Butt", "Square", NULL };
  self->stroke_cap = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->stroke_cap), "Line Cap");
  adw_combo_row_set_model (self->stroke_cap, G_LIST_MODEL (gtk_string_list_new (caps)));
  g_signal_connect (self->stroke_cap, "notify::selected", G_CALLBACK (on_stroke_edited), self);
  adw_preferences_group_add (sk_grp, GTK_WIDGET (self->stroke_cap));

  const char *mks[] = { "None", "Arrow", "Dot", "Diamond", NULL };
  self->marker_start = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->marker_start), "Start Arrow");
  adw_combo_row_set_model (self->marker_start, G_LIST_MODEL (gtk_string_list_new (mks)));
  g_signal_connect (self->marker_start, "notify::selected", G_CALLBACK (on_stroke_edited), self);
  adw_preferences_group_add (sk_grp, GTK_WIDGET (self->marker_start));

  self->marker_end = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->marker_end), "End Arrow");
  adw_combo_row_set_model (self->marker_end, G_LIST_MODEL (gtk_string_list_new (mks)));
  g_signal_connect (self->marker_end, "notify::selected", G_CALLBACK (on_stroke_edited), self);
  adw_preferences_group_add (sk_grp, GTK_WIDGET (self->marker_end));
  gtk_box_append (GTK_BOX (self->sel_box), GTK_WIDGET (sk_grp));

  /* Opacity */
  AdwPreferencesGroup *app_grp = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (app_grp, "Appearance");
  AdwActionRow *op_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (op_row), "Opacity");
  self->opacity_scale = GTK_SCALE (gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 100, 5));
  gtk_widget_set_size_request (GTK_WIDGET (self->opacity_scale), 130, -1);
  gtk_scale_set_draw_value (self->opacity_scale, TRUE);
  g_signal_connect (self->opacity_scale, "value-changed", G_CALLBACK (on_opacity_changed), self);
  adw_action_row_add_suffix (op_row, GTK_WIDGET (self->opacity_scale));
  adw_preferences_group_add (app_grp, GTK_WIDGET (op_row));
  gtk_box_append (GTK_BOX (self->sel_box), GTK_WIDGET (app_grp));

  /* Shape & Path */
  self->shape_group = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (self->shape_group, "Shape &amp; Path");
  self->rect_rx_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (0, 200, 2));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->rect_rx_row), "Corner Radius");
  g_signal_connect (self->rect_rx_row, "notify::value", G_CALLBACK (on_shape_edited), self);
  adw_preferences_group_add (self->shape_group, GTK_WIDGET (self->rect_rx_row));

  self->poly_sides_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (3, 24, 1));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->poly_sides_row), "Sides / Points");
  g_signal_connect (self->poly_sides_row, "notify::value", G_CALLBACK (on_shape_edited), self);
  adw_preferences_group_add (self->shape_group, GTK_WIDGET (self->poly_sides_row));

  self->poly_star_row = ADW_SWITCH_ROW (adw_switch_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->poly_star_row), "Star Mode");
  g_signal_connect (self->poly_star_row, "notify::active", G_CALLBACK (on_shape_edited), self);
  adw_preferences_group_add (self->shape_group, GTK_WIDGET (self->poly_star_row));

  self->poly_inner_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (0.15, 0.9, 0.05));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->poly_inner_row), "Star Inner Ratio");
  adw_spin_row_set_digits (self->poly_inner_row, 2);
  g_signal_connect (self->poly_inner_row, "notify::value", G_CALLBACK (on_shape_edited), self);
  adw_preferences_group_add (self->shape_group, GTK_WIDGET (self->poly_inner_row));

  self->text_content_row = ADW_ENTRY_ROW (adw_entry_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->text_content_row), "Text");
  g_signal_connect (self->text_content_row, "changed", G_CALLBACK (on_text_changed_cb), self);
  adw_preferences_group_add (self->shape_group, GTK_WIDGET (self->text_content_row));

  self->text_font_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->text_font_row), "Font");
  self->text_font_btn = GTK_FONT_DIALOG_BUTTON (gtk_font_dialog_button_new (gtk_font_dialog_new ()));
  gtk_font_dialog_button_set_level (self->text_font_btn, GTK_FONT_LEVEL_FAMILY);
  gtk_font_dialog_button_set_use_font (self->text_font_btn, FALSE);
  gtk_widget_set_valign (GTK_WIDGET (self->text_font_btn), GTK_ALIGN_CENTER);
  g_signal_connect (self->text_font_btn, "notify::font-desc", G_CALLBACK (on_text_prop_cb), self);
  adw_action_row_add_suffix (self->text_font_row, GTK_WIDGET (self->text_font_btn));
  adw_preferences_group_add (self->shape_group, GTK_WIDGET (self->text_font_row));

  self->text_size_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (6, 256, 2));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->text_size_row), "Font Size");
  g_signal_connect (self->text_size_row, "notify::value", G_CALLBACK (on_text_prop_cb), self);
  adw_preferences_group_add (self->shape_group, GTK_WIDGET (self->text_size_row));

  self->text_style_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->text_style_row), "Style &amp; Align");
  GtkWidget *tsb = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_set_valign (tsb, GTK_ALIGN_CENTER);
  self->bold_btn = GTK_TOGGLE_BUTTON (gtk_toggle_button_new ());
  gtk_button_set_icon_name (GTK_BUTTON (self->bold_btn), "format-text-bold-symbolic");
  g_signal_connect (self->bold_btn, "toggled", G_CALLBACK (on_text_toggled_cb), self);
  self->italic_btn = GTK_TOGGLE_BUTTON (gtk_toggle_button_new ());
  gtk_button_set_icon_name (GTK_BUTTON (self->italic_btn), "format-text-italic-symbolic");
  g_signal_connect (self->italic_btn, "toggled", G_CALLBACK (on_text_toggled_cb), self);
  gtk_box_append (GTK_BOX (tsb), GTK_WIDGET (self->bold_btn));
  gtk_box_append (GTK_BOX (tsb), GTK_WIDGET (self->italic_btn));
  gtk_box_append (GTK_BOX (tsb), gtk_separator_new (GTK_ORIENTATION_VERTICAL));

  static const char *const ALIGN_ICONS[3] = {
    "format-justify-left-symbolic",
    "format-justify-center-symbolic",
    "format-justify-right-symbolic",
  };
  GtkToggleButton *first_al = NULL;
  for (int i = 0; i < 3; i++) {
    GtkWidget *ab = gtk_toggle_button_new ();
    gtk_button_set_icon_name (GTK_BUTTON (ab), ALIGN_ICONS[i]);
    if (!first_al) {
      first_al = GTK_TOGGLE_BUTTON (ab);
      gtk_toggle_button_set_active (first_al, TRUE);
    } else {
      gtk_toggle_button_set_group (GTK_TOGGLE_BUTTON (ab), first_al);
    }
    g_signal_connect (ab, "toggled", G_CALLBACK (on_text_align_toggled_cb), self);
    gtk_box_append (GTK_BOX (tsb), ab);
    self->align_btns[i] = GTK_TOGGLE_BUTTON (ab);
  }
  adw_action_row_add_suffix (self->text_style_row, tsb);
  adw_preferences_group_add (self->shape_group, GTK_WIDGET (self->text_style_row));

  self->path_actions_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->path_actions_row), "Path Actions");
  GtkWidget *pb = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_set_valign (pb, GTK_ALIGN_CENTER);
  GtkWidget *p_cls = gtk_button_new_with_label ("Close/Open");
  g_signal_connect (p_cls, "clicked", G_CALLBACK (on_toggle_path_closed), self);
  GtkWidget *p_smt = gtk_button_new_with_label ("Smooth");
  g_signal_connect (p_smt, "clicked", G_CALLBACK (on_smooth_path), self);
  gtk_box_append (GTK_BOX (pb), p_cls);
  gtk_box_append (GTK_BOX (pb), p_smt);
  adw_action_row_add_suffix (self->path_actions_row, pb);
  adw_preferences_group_add (self->shape_group, GTK_WIDGET (self->path_actions_row));

  self->to_path_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->to_path_row), "Vector Path");
  GtkWidget *tpb = make_action_btn (self, "Convert to Path", NULL, NULL, "to-path");
  gtk_widget_set_valign (tpb, GTK_ALIGN_CENTER);
  adw_action_row_add_suffix (self->to_path_row, tpb);
  adw_preferences_group_add (self->shape_group, GTK_WIDGET (self->to_path_row));
  gtk_box_append (GTK_BOX (self->sel_box), GTK_WIDGET (self->shape_group));

  /* Arrange & Align */
  AdwPreferencesGroup *arr_grp = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (arr_grp, "Arrange &amp; Align");
  AdwActionRow *al_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (al_row), "Align");
  GtkWidget *ab = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class (ab, "linked");
  gtk_widget_set_valign (ab, GTK_ALIGN_CENTER);
  const char *al_lbls[6] = { "L", "C", "R", "T", "M", "B" };
  const char *al_acts[6] = { "align-left", "align-center-h", "align-right", "align-top", "align-center-v", "align-bottom" };
  for (int i = 0; i < 6; i++)
    gtk_box_append (GTK_BOX (ab), make_action_btn (self, al_lbls[i], NULL, al_acts[i], al_acts[i]));
  adw_action_row_add_suffix (al_row, ab);
  adw_preferences_group_add (arr_grp, GTK_WIDGET (al_row));

  AdwActionRow *z_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (z_row), "Order &amp; Group");
  GtkWidget *zb = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class (zb, "linked");
  gtk_widget_set_valign (zb, GTK_ALIGN_CENTER);
  gtk_box_append (GTK_BOX (zb), make_action_btn (self, NULL, "go-top-symbolic", "Bring to Front", "bring-front"));
  gtk_box_append (GTK_BOX (zb), make_action_btn (self, NULL, "go-up-symbolic", "Raise", "raise"));
  gtk_box_append (GTK_BOX (zb), make_action_btn (self, NULL, "go-down-symbolic", "Lower", "lower"));
  gtk_box_append (GTK_BOX (zb), make_action_btn (self, NULL, "go-bottom-symbolic", "Send to Back", "send-back"));
  adw_action_row_add_suffix (z_row, zb);
  adw_preferences_group_add (arr_grp, GTK_WIDGET (z_row));

  AdwActionRow *grp_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (grp_row), "Grouping");
  GtkWidget *gpb = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_set_valign (gpb, GTK_ALIGN_CENTER);
  gtk_box_append (GTK_BOX (gpb), make_action_btn (self, "Group", NULL, "Group (Ctrl+G)", "group"));
  gtk_box_append (GTK_BOX (gpb), make_action_btn (self, "Ungroup", NULL, "Ungroup (Ctrl+Shift+G)", "ungroup"));
  adw_action_row_add_suffix (grp_row, gpb);
  adw_preferences_group_add (arr_grp, GTK_WIDGET (grp_row));
  gtk_box_append (GTK_BOX (self->sel_box), GTK_WIDGET (arr_grp));

  /* Canvas / Defaults groups */
  self->canvas_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 14);
  gtk_box_append (GTK_BOX (root), self->canvas_box);

  AdwPreferencesGroup *def_grp = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (def_grp, "New Shape Style");
  adw_preferences_group_set_description (def_grp, "Pick fill and stroke colors before drawing");
  AdwActionRow *df_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (df_row), "Default Fill");
  self->def_fill_btn = GTK_COLOR_DIALOG_BUTTON (gtk_color_dialog_button_new (gtk_color_dialog_new ()));
  gtk_widget_set_valign (GTK_WIDGET (self->def_fill_btn), GTK_ALIGN_CENTER);
  g_signal_connect (self->def_fill_btn, "notify::rgba", G_CALLBACK (on_default_style_edited), self);
  adw_action_row_add_suffix (df_row, GTK_WIDGET (self->def_fill_btn));
  adw_preferences_group_add (def_grp, GTK_WIDGET (df_row));

  AdwActionRow *ds_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ds_row), "Default Stroke");
  self->def_stroke_btn = GTK_COLOR_DIALOG_BUTTON (gtk_color_dialog_button_new (gtk_color_dialog_new ()));
  gtk_widget_set_valign (GTK_WIDGET (self->def_stroke_btn), GTK_ALIGN_CENTER);
  g_signal_connect (self->def_stroke_btn, "notify::rgba", G_CALLBACK (on_default_style_edited), self);
  adw_action_row_add_suffix (ds_row, GTK_WIDGET (self->def_stroke_btn));
  adw_preferences_group_add (def_grp, GTK_WIDGET (ds_row));

  self->def_sw_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (0.5, 64.0, 0.5));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->def_sw_row), "Default Stroke Width");
  adw_spin_row_set_digits (self->def_sw_row, 1);
  g_signal_connect (self->def_sw_row, "notify::value", G_CALLBACK (on_default_style_edited), self);
  adw_preferences_group_add (def_grp, GTK_WIDGET (self->def_sw_row));
  gtk_box_append (GTK_BOX (self->canvas_box), GTK_WIDGET (def_grp));

  AdwPreferencesGroup *cg = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (cg, "Canvas &amp; Grid");
  self->cw_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (16, 8192, 10));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->cw_row), "Canvas Width");
  g_signal_connect (self->cw_row, "notify::value", G_CALLBACK (on_canvas_props_edited), self);
  adw_preferences_group_add (cg, GTK_WIDGET (self->cw_row));

  self->ch_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (16, 8192, 10));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->ch_row), "Canvas Height");
  g_signal_connect (self->ch_row, "notify::value", G_CALLBACK (on_canvas_props_edited), self);
  adw_preferences_group_add (cg, GTK_WIDGET (self->ch_row));

  const char *bgs[] = { "Transparent", "White", "Light Gray", "Dark", NULL };
  self->bg_combo = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->bg_combo), "Background");
  adw_combo_row_set_model (self->bg_combo, G_LIST_MODEL (gtk_string_list_new (bgs)));
  g_signal_connect (self->bg_combo, "notify::selected", G_CALLBACK (on_canvas_props_edited), self);
  adw_preferences_group_add (cg, GTK_WIDGET (self->bg_combo));

  self->grid_show_row = ADW_SWITCH_ROW (adw_switch_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->grid_show_row), "Show Grid");
  g_signal_connect (self->grid_show_row, "notify::active", G_CALLBACK (on_canvas_props_edited), self);
  adw_preferences_group_add (cg, GTK_WIDGET (self->grid_show_row));

  self->grid_snap_row = ADW_SWITCH_ROW (adw_switch_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->grid_snap_row), "Snap to Grid");
  g_signal_connect (self->grid_snap_row, "notify::active", G_CALLBACK (on_canvas_props_edited), self);
  adw_preferences_group_add (cg, GTK_WIDGET (self->grid_snap_row));

  self->obj_snap_row = ADW_SWITCH_ROW (adw_switch_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->obj_snap_row), "Smart Object Guides");
  g_signal_connect (self->obj_snap_row, "notify::active", G_CALLBACK (on_canvas_props_edited), self);
  adw_preferences_group_add (cg, GTK_WIDGET (self->obj_snap_row));

  self->grid_size_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (4, 200, 4));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->grid_size_row), "Grid Spacing");
  g_signal_connect (self->grid_size_row, "notify::value", G_CALLBACK (on_canvas_props_edited), self);
  adw_preferences_group_add (cg, GTK_WIDGET (self->grid_size_row));
  gtk_box_append (GTK_BOX (self->canvas_box), GTK_WIDGET (cg));
}

SplineInspector *
spline_inspector_new (SplineDocument *doc)
{
  SplineInspector *self = g_object_new (SPLINE_TYPE_INSPECTOR, NULL);
  spline_inspector_refresh (self, doc, NULL);
  return self;
}

void
spline_inspector_refresh (SplineInspector *self, SplineDocument *doc, GHashTable *selection)
{
  self->doc = doc;
  g_hash_table_remove_all (self->selection);
  if (selection) {
    GHashTableIter it; gpointer k;
    g_hash_table_iter_init (&it, selection);
    while (g_hash_table_iter_next (&it, &k, NULL))
      g_hash_table_add (self->selection, g_strdup ((const char *) k));
  }
  if (!doc) return;

  g_autoptr (GPtrArray) elems = selected_elements (self);
  self->updating = TRUE;

  if (elems->len == 0) {
    gtk_widget_set_visible (self->sel_box, FALSE);
    gtk_widget_set_visible (self->canvas_box, TRUE);
    GdkRGBA df = col_to_rgba (doc->default_style.fill.color);
    GdkRGBA ds = col_to_rgba (doc->default_style.stroke.color);
    gtk_color_dialog_button_set_rgba (self->def_fill_btn, &df);
    gtk_color_dialog_button_set_rgba (self->def_stroke_btn, &ds);
    adw_spin_row_set_value (self->def_sw_row, doc->default_style.stroke.width);
    adw_spin_row_set_value (self->cw_row, doc->width);
    adw_spin_row_set_value (self->ch_row, doc->height);
    guint bgi = 0;
    if (g_ascii_strcasecmp (doc->background, "#ffffff") == 0) bgi = 1;
    else if (g_ascii_strcasecmp (doc->background, "#f6f5f4") == 0) bgi = 2;
    else if (g_ascii_strcasecmp (doc->background, "#241f31") == 0) bgi = 3;
    adw_combo_row_set_selected (self->bg_combo, bgi);
    adw_switch_row_set_active (self->grid_show_row, doc->show_grid);
    adw_switch_row_set_active (self->grid_snap_row, doc->snap_to_grid);
    adw_switch_row_set_active (self->obj_snap_row, doc->snap_to_objects);
    adw_spin_row_set_value (self->grid_size_row, doc->grid_size);
    self->updating = FALSE;
    return;
  }

  gtk_widget_set_visible (self->sel_box, TRUE);
  gtk_widget_set_visible (self->canvas_box, FALSE);

  SplineElement *primary = g_ptr_array_index (elems, 0);
  SplineRect bb = spline_element_world_bbox (primary, NULL);
  for (guint i = 1; i < elems->len; i++)
    bb = spline_rect_union (bb, spline_element_world_bbox (g_ptr_array_index (elems, i), NULL));
  adw_spin_row_set_value (self->x_row, bb.x);
  adw_spin_row_set_value (self->y_row, bb.y);
  adw_spin_row_set_value (self->w_row, MAX (1.0, bb.w));
  adw_spin_row_set_value (self->h_row, MAX (1.0, bb.h));
  adw_spin_row_set_value (self->rot_row, primary->rotation);

  guint fidx = (primary->style.fill.kind == SPLINE_FILL_NONE)   ? 1 :
               (primary->style.fill.kind == SPLINE_FILL_LINEAR) ? 2 :
               (primary->style.fill.kind == SPLINE_FILL_RADIAL) ? 3 : 0;
  adw_combo_row_set_selected (self->fill_kind, fidx);
  GdkRGBA fr = col_to_rgba (primary->style.fill.color);
  gtk_color_dialog_button_set_rgba (self->fill_color_btn, &fr);
  char hex[16]; spline_color_to_hex (primary->style.fill.color, FALSE, hex, sizeof (hex));
  gtk_editable_set_text (GTK_EDITABLE (self->fill_hex_entry), hex);

  gboolean is_solid = (primary->style.fill.kind == SPLINE_FILL_SOLID);
  gboolean is_grad = (primary->style.fill.kind == SPLINE_FILL_LINEAR ||
                      primary->style.fill.kind == SPLINE_FILL_RADIAL);
  gtk_widget_set_visible (GTK_WIDGET (self->fill_color_row), is_solid);
  gtk_widget_set_visible (GTK_WIDGET (self->grad_stops_row), is_grad);
  gtk_widget_set_visible (GTK_WIDGET (self->grad_angle_row),
                          primary->style.fill.kind == SPLINE_FILL_LINEAR);
  if (is_grad) {
    GArray *stops = (primary->style.fill.kind == SPLINE_FILL_RADIAL)
                        ? primary->style.fill.radial.stops
                        : primary->style.fill.linear.stops;
    if (stops && stops->len >= 2) {
      GdkRGBA c1 = col_to_rgba (g_array_index (stops, SplineGradStop, 0).color);
      GdkRGBA c2 = col_to_rgba (g_array_index (stops, SplineGradStop, stops->len - 1).color);
      gtk_color_dialog_button_set_rgba (self->grad_c1_btn, &c1);
      gtk_color_dialog_button_set_rgba (self->grad_c2_btn, &c2);
    }
    adw_spin_row_set_value (self->grad_angle_row, primary->style.fill.linear.angle);
  }

  adw_switch_row_set_active (self->stroke_enabled, primary->style.stroke.enabled);
  GdkRGBA sr = col_to_rgba (primary->style.stroke.color);
  gtk_color_dialog_button_set_rgba (self->stroke_color_btn, &sr);
  adw_spin_row_set_value (self->stroke_width, primary->style.stroke.width);
  adw_combo_row_set_selected (self->stroke_dash, (guint) primary->style.stroke.dash_preset);
  guint cap_i = (primary->style.stroke.linecap == SPLINE_CAP_BUTT) ? 1 :
                (primary->style.stroke.linecap == SPLINE_CAP_SQUARE) ? 2 : 0;
  adw_combo_row_set_selected (self->stroke_cap, cap_i);
  adw_combo_row_set_selected (self->marker_start, (guint) primary->style.stroke.marker_start);
  adw_combo_row_set_selected (self->marker_end, (guint) primary->style.stroke.marker_end);
  gtk_range_set_value (GTK_RANGE (self->opacity_scale), primary->style.opacity * 100.0);

  SplineElement *single = (elems->len == 1) ? primary : NULL;
  gtk_widget_set_visible (GTK_WIDGET (self->rect_rx_row), single && single->type == SPLINE_ELEM_RECT);
  if (single && single->type == SPLINE_ELEM_RECT)
    adw_spin_row_set_value (self->rect_rx_row, single->data.rect.rx);

  gboolean is_poly = (single && single->type == SPLINE_ELEM_POLYGON);
  gtk_widget_set_visible (GTK_WIDGET (self->poly_sides_row), is_poly);
  gtk_widget_set_visible (GTK_WIDGET (self->poly_star_row), is_poly);
  gtk_widget_set_visible (GTK_WIDGET (self->poly_inner_row), is_poly && single->data.poly.is_star);
  if (is_poly) {
    adw_spin_row_set_value (self->poly_sides_row, single->data.poly.sides);
    adw_switch_row_set_active (self->poly_star_row, single->data.poly.is_star);
    adw_spin_row_set_value (self->poly_inner_row, single->data.poly.inner_ratio);
  }

  gboolean is_text = (single && single->type == SPLINE_ELEM_TEXT);
  gtk_widget_set_visible (GTK_WIDGET (self->text_content_row), is_text);
  gtk_widget_set_visible (GTK_WIDGET (self->text_font_row), is_text);
  gtk_widget_set_visible (GTK_WIDGET (self->text_size_row), is_text);
  gtk_widget_set_visible (GTK_WIDGET (self->text_style_row), is_text);
  if (is_text) {
    gtk_editable_set_text (GTK_EDITABLE (self->text_content_row), single->data.text.text ? single->data.text.text : "");
    const char *ff = (single->data.text.font_family && *single->data.text.font_family)
                         ? single->data.text.font_family
                         : "Cantarell";
    PangoFontDescription *cur_d = gtk_font_dialog_button_get_font_desc (self->text_font_btn);
    if (!cur_d || g_strcmp0 (pango_font_description_get_family (cur_d), ff) != 0) {
      PangoFontDescription *nd = pango_font_description_new ();
      pango_font_description_set_family (nd, ff);
      gtk_font_dialog_button_set_font_desc (self->text_font_btn, nd);
      pango_font_description_free (nd);
    }
    adw_spin_row_set_value (self->text_size_row, single->data.text.font_size);
    gtk_toggle_button_set_active (self->bold_btn, single->data.text.bold);
    gtk_toggle_button_set_active (self->italic_btn, single->data.text.italic);
    gtk_toggle_button_set_active (self->align_btns[CLAMP ((int) single->data.text.align, 0, 2)], TRUE);
  }

  gboolean is_path = (single && single->type == SPLINE_ELEM_PATH);
  gboolean can_conv = (single && (single->type == SPLINE_ELEM_RECT ||
                                  single->type == SPLINE_ELEM_ELLIPSE ||
                                  single->type == SPLINE_ELEM_LINE ||
                                  single->type == SPLINE_ELEM_POLYGON));
  gtk_widget_set_visible (GTK_WIDGET (self->path_actions_row), is_path);
  gtk_widget_set_visible (GTK_WIDGET (self->to_path_row), can_conv);
  gtk_widget_set_visible (GTK_WIDGET (self->shape_group),
                          (single && (single->type == SPLINE_ELEM_RECT || is_poly || is_text || is_path)) || can_conv);

  self->updating = FALSE;
}
