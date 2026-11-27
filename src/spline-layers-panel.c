#include "spline-layers-panel.h"

enum {
  SIG_DOCUMENT_CHANGED,
  SIG_SELECTION_CHANGED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _SplineLayersPanel {
  GtkBox parent_instance;

  SplineDocument *doc;
  GHashTable *selection;
  GtkListBox *list;
  gboolean updating;
};

G_DEFINE_FINAL_TYPE (SplineLayersPanel, spline_layers_panel, GTK_TYPE_BOX)

static void
free_closure_str (gpointer data, GClosure *closure G_GNUC_UNUSED)
{
  g_free (data);
}

static const char *
icon_for_element (const SplineElement *el)
{
  switch (el->type) {
    case SPLINE_ELEM_RECT:    return "tool-rect-symbolic";
    case SPLINE_ELEM_ELLIPSE: return "tool-ellipse-symbolic";
    case SPLINE_ELEM_LINE:    return "tool-line-symbolic";
    case SPLINE_ELEM_POLYGON: return el->data.poly.is_star ? "tool-star-symbolic" : "tool-polygon-symbolic";
    case SPLINE_ELEM_PATH:    return "tool-pen-symbolic";
    case SPLINE_ELEM_TEXT:    return "tool-text-symbolic";
    case SPLINE_ELEM_GROUP:   return "view-list-symbolic";
  }
  return "insert-object-symbolic";
}

static void
on_rows_selected (GtkListBox *box, gpointer user_data)
{
  SplineLayersPanel *self = SPLINE_LAYERS_PANEL (user_data);
  if (self->updating || !self->doc) return;

  g_autoptr (GList) rows = gtk_list_box_get_selected_rows (box);
  g_autoptr (GHashTable) sel = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  for (GList *l = rows; l != NULL; l = l->next) {
    GtkWidget *row = GTK_WIDGET (l->data);
    const char *kind = g_object_get_data (G_OBJECT (row), "kind");
    const char *id = g_object_get_data (G_OBJECT (row), "id");
    if (g_strcmp0 (kind, "layer") == 0 && id) {
      g_free (self->doc->active_layer_id);
      self->doc->active_layer_id = g_strdup (id);
    } else if (g_strcmp0 (kind, "element") == 0 && id) {
      g_hash_table_add (sel, g_strdup (id));
    }
  }
  if (g_hash_table_size (sel) > 0 || rows == NULL) {
    g_hash_table_remove_all (self->selection);
    GHashTableIter it; gpointer k;
    g_hash_table_iter_init (&it, sel);
    while (g_hash_table_iter_next (&it, &k, NULL))
      g_hash_table_add (self->selection, g_strdup ((const char *) k));
    g_signal_emit (self, signals[SIG_SELECTION_CHANGED], 0, self->selection);
  }
}

static void
on_toggle_layer_vis (GtkToggleButton *btn, gpointer user_data)
{
  SplineLayersPanel *self = g_object_get_data (G_OBJECT (btn), "panel");
  const char *lid = (const char *) user_data;
  if (self->updating || !self->doc) return;
  for (guint i = 0; i < self->doc->layers->len; i++) {
    SplineLayer *l = g_ptr_array_index (self->doc->layers, i);
    if (g_strcmp0 (l->id, lid) == 0) {
      spline_document_push_undo (self->doc, "Toggle Layer Visibility", NULL);
      l->visible = gtk_toggle_button_get_active (btn);
      self->doc->modified = TRUE;
      g_signal_emit (self, signals[SIG_DOCUMENT_CHANGED], 0);
      break;
    }
  }
}

static void
on_toggle_layer_lock (GtkToggleButton *btn, gpointer user_data)
{
  SplineLayersPanel *self = g_object_get_data (G_OBJECT (btn), "panel");
  const char *lid = (const char *) user_data;
  if (self->updating || !self->doc) return;
  for (guint i = 0; i < self->doc->layers->len; i++) {
    SplineLayer *l = g_ptr_array_index (self->doc->layers, i);
    if (g_strcmp0 (l->id, lid) == 0) {
      spline_document_push_undo (self->doc, "Toggle Layer Lock", NULL);
      l->locked = gtk_toggle_button_get_active (btn);
      self->doc->modified = TRUE;
      g_signal_emit (self, signals[SIG_DOCUMENT_CHANGED], 0);
      break;
    }
  }
}

static void
on_toggle_elem_vis (GtkToggleButton *btn, gpointer user_data)
{
  SplineLayersPanel *self = g_object_get_data (G_OBJECT (btn), "panel");
  const char *eid = (const char *) user_data;
  if (self->updating || !self->doc) return;
  SplineElement *el = spline_document_find_element (self->doc, eid);
  if (el) {
    spline_document_push_undo (self->doc, "Toggle Visibility", NULL);
    el->visible = gtk_toggle_button_get_active (btn);
    self->doc->modified = TRUE;
    g_signal_emit (self, signals[SIG_DOCUMENT_CHANGED], 0);
  }
}

static void
on_toggle_elem_lock (GtkToggleButton *btn, gpointer user_data)
{
  SplineLayersPanel *self = g_object_get_data (G_OBJECT (btn), "panel");
  const char *eid = (const char *) user_data;
  if (self->updating || !self->doc) return;
  SplineElement *el = spline_document_find_element (self->doc, eid);
  if (el) {
    spline_document_push_undo (self->doc, "Toggle Lock", NULL);
    el->locked = gtk_toggle_button_get_active (btn);
    self->doc->modified = TRUE;
    g_signal_emit (self, signals[SIG_DOCUMENT_CHANGED], 0);
  }
}

static void
on_add_layer (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  SplineLayersPanel *self = SPLINE_LAYERS_PANEL (user_data);
  if (!self->doc) return;
  spline_document_push_undo (self->doc, "Add Layer", NULL);
  spline_document_add_layer (self->doc, NULL);
  g_signal_emit (self, signals[SIG_DOCUMENT_CHANGED], 0);
}

static void
on_move_up (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  SplineLayersPanel *self = SPLINE_LAYERS_PANEL (user_data);
  if (!self->doc || g_hash_table_size (self->selection) == 0) return;
  spline_document_push_undo (self->doc, "Raise", NULL);
  if (spline_document_z_order (self->doc, self->selection, "up"))
    g_signal_emit (self, signals[SIG_DOCUMENT_CHANGED], 0);
}

static void
on_move_down (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  SplineLayersPanel *self = SPLINE_LAYERS_PANEL (user_data);
  if (!self->doc || g_hash_table_size (self->selection) == 0) return;
  spline_document_push_undo (self->doc, "Lower", NULL);
  if (spline_document_z_order (self->doc, self->selection, "down"))
    g_signal_emit (self, signals[SIG_DOCUMENT_CHANGED], 0);
}

static void
on_delete_clicked (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  SplineLayersPanel *self = SPLINE_LAYERS_PANEL (user_data);
  if (!self->doc) return;
  if (g_hash_table_size (self->selection) > 0) {
    spline_document_push_undo (self->doc, "Delete", NULL);
    spline_document_remove_elements (self->doc, self->selection);
    g_hash_table_remove_all (self->selection);
    g_signal_emit (self, signals[SIG_SELECTION_CHANGED], 0, self->selection);
    g_signal_emit (self, signals[SIG_DOCUMENT_CHANGED], 0);
  } else if (self->doc->layers->len > 1) {
    spline_document_push_undo (self->doc, "Remove Layer", NULL);
    spline_document_remove_layer (self->doc, self->doc->active_layer_id);
    g_signal_emit (self, signals[SIG_DOCUMENT_CHANGED], 0);
  }
}

static void
spline_layers_panel_finalize (GObject *object)
{
  SplineLayersPanel *self = SPLINE_LAYERS_PANEL (object);
  g_clear_pointer (&self->selection, g_hash_table_unref);
  G_OBJECT_CLASS (spline_layers_panel_parent_class)->finalize (object);
}

static void
spline_layers_panel_class_init (SplineLayersPanelClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = spline_layers_panel_finalize;
  signals[SIG_DOCUMENT_CHANGED] = g_signal_new ("document-changed", G_TYPE_FROM_CLASS (klass),
                                                G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[SIG_SELECTION_CHANGED] = g_signal_new ("selection-changed", G_TYPE_FROM_CLASS (klass),
                                                 G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE,
                                                 1, G_TYPE_HASH_TABLE);
}

static void
spline_layers_panel_init (SplineLayersPanel *self)
{
  gtk_orientable_set_orientation (GTK_ORIENTABLE (self), GTK_ORIENTATION_VERTICAL);
  self->selection = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  GtkWidget *tb = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_set_margin_top (tb, 6);
  gtk_widget_set_margin_bottom (tb, 6);
  gtk_widget_set_margin_start (tb, 8);
  gtk_widget_set_margin_end (tb, 8);

  GtkWidget *add_btn = gtk_button_new_from_icon_name ("list-add-symbolic");
  gtk_widget_set_tooltip_text (add_btn, "Add Layer");
  g_signal_connect (add_btn, "clicked", G_CALLBACK (on_add_layer), self);
  gtk_box_append (GTK_BOX (tb), add_btn);

  GtkWidget *up_btn = gtk_button_new_from_icon_name ("go-up-symbolic");
  gtk_widget_set_tooltip_text (up_btn, "Move Selected Up");
  g_signal_connect (up_btn, "clicked", G_CALLBACK (on_move_up), self);
  gtk_box_append (GTK_BOX (tb), up_btn);

  GtkWidget *dn_btn = gtk_button_new_from_icon_name ("go-down-symbolic");
  gtk_widget_set_tooltip_text (dn_btn, "Move Selected Down");
  g_signal_connect (dn_btn, "clicked", G_CALLBACK (on_move_down), self);
  gtk_box_append (GTK_BOX (tb), dn_btn);

  GtkWidget *sp = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_set_hexpand (sp, TRUE);
  gtk_box_append (GTK_BOX (tb), sp);

  GtkWidget *del_btn = gtk_button_new_from_icon_name ("edit-delete-symbolic");
  gtk_widget_set_tooltip_text (del_btn, "Delete Selected / Active Layer");
  g_signal_connect (del_btn, "clicked", G_CALLBACK (on_delete_clicked), self);
  gtk_box_append (GTK_BOX (tb), del_btn);

  gtk_box_append (GTK_BOX (self), tb);
  gtk_box_append (GTK_BOX (self), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL));

  GtkWidget *scroll = gtk_scrolled_window_new ();
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand (scroll, TRUE);

  self->list = GTK_LIST_BOX (gtk_list_box_new ());
  gtk_list_box_set_selection_mode (self->list, GTK_SELECTION_MULTIPLE);
  gtk_widget_add_css_class (GTK_WIDGET (self->list), "navigation-sidebar");
  g_signal_connect (self->list, "selected-rows-changed", G_CALLBACK (on_rows_selected), self);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), GTK_WIDGET (self->list));
  gtk_box_append (GTK_BOX (self), scroll);
}

SplineLayersPanel *
spline_layers_panel_new (SplineDocument *doc)
{
  SplineLayersPanel *self = g_object_new (SPLINE_TYPE_LAYERS_PANEL, NULL);
  spline_layers_panel_refresh (self, doc, NULL);
  return self;
}

void
spline_layers_panel_refresh (SplineLayersPanel *self, SplineDocument *doc, GHashTable *selection)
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

  self->updating = TRUE;
  GtkWidget *ch;
  while ((ch = gtk_widget_get_first_child (GTK_WIDGET (self->list))) != NULL)
    gtk_list_box_remove (self->list, ch);

  for (int li = (int) doc->layers->len - 1; li >= 0; li--) {
    const SplineLayer *lyr = g_ptr_array_index (doc->layers, (guint) li);
    GtkWidget *lrow = gtk_list_box_row_new ();
    g_object_set_data (G_OBJECT (lrow), "kind", "layer");
    g_object_set_data_full (G_OBJECT (lrow), "id", g_strdup (lyr->id), g_free);

    GtkWidget *lbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class (lbox, "spline-layer-row");
    gtk_widget_add_css_class (lbox, "spline-layer-header");
    gtk_box_append (GTK_BOX (lbox), gtk_image_new_from_icon_name ("folder-symbolic"));

    gboolean is_active = g_strcmp0 (lyr->id, doc->active_layer_id) == 0;
    g_autofree char *ltitle = g_strdup_printf ("%s%s", lyr->name, is_active ? " •" : "");
    GtkWidget *llbl = gtk_label_new (ltitle);
    gtk_label_set_xalign (GTK_LABEL (llbl), 0.0f);
    gtk_widget_set_hexpand (llbl, TRUE);
    gtk_label_set_ellipsize (GTK_LABEL (llbl), PANGO_ELLIPSIZE_END);
    gtk_box_append (GTK_BOX (lbox), llbl);

    GtkWidget *lv = gtk_toggle_button_new ();
    gtk_widget_add_css_class (lv, "flat");
    gtk_widget_add_css_class (lv, "spline-compact-btn");
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (lv), lyr->visible);
    gtk_button_set_icon_name (GTK_BUTTON (lv), lyr->visible ? "view-reveal-symbolic" : "view-conceal-symbolic");
    g_object_set_data (G_OBJECT (lv), "panel", self);
    g_signal_connect_data (lv, "toggled", G_CALLBACK (on_toggle_layer_vis),
                           g_strdup (lyr->id), free_closure_str, 0);
    gtk_box_append (GTK_BOX (lbox), lv);

    GtkWidget *lk = gtk_toggle_button_new ();
    gtk_widget_add_css_class (lk, "flat");
    gtk_widget_add_css_class (lk, "spline-compact-btn");
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (lk), lyr->locked);
    gtk_button_set_icon_name (GTK_BUTTON (lk), lyr->locked ? "changes-prevent-symbolic" : "changes-allow-symbolic");
    g_object_set_data (G_OBJECT (lk), "panel", self);
    g_signal_connect_data (lk, "toggled", G_CALLBACK (on_toggle_layer_lock),
                           g_strdup (lyr->id), free_closure_str, 0);
    gtk_box_append (GTK_BOX (lbox), lk);

    gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (lrow), lbox);
    gtk_list_box_append (self->list, lrow);

    for (int ei = (int) lyr->children->len - 1; ei >= 0; ei--) {
      const SplineElement *el = g_ptr_array_index (lyr->children, (guint) ei);
      GtkWidget *erow = gtk_list_box_row_new ();
      g_object_set_data (G_OBJECT (erow), "kind", "element");
      g_object_set_data_full (G_OBJECT (erow), "id", g_strdup (el->id), g_free);

      GtkWidget *ebox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
      gtk_widget_add_css_class (ebox, "spline-layer-row");
      gtk_widget_set_margin_start (ebox, 14);
      gtk_box_append (GTK_BOX (ebox), gtk_image_new_from_icon_name (icon_for_element (el)));

      GtkWidget *elbl = gtk_label_new ((el->name && *el->name) ? el->name : el->id);
      gtk_label_set_xalign (GTK_LABEL (elbl), 0.0f);
      gtk_widget_set_hexpand (elbl, TRUE);
      gtk_label_set_ellipsize (GTK_LABEL (elbl), PANGO_ELLIPSIZE_END);
      gtk_box_append (GTK_BOX (ebox), elbl);

      GtkWidget *ev = gtk_toggle_button_new ();
      gtk_widget_add_css_class (ev, "flat");
      gtk_widget_add_css_class (ev, "spline-compact-btn");
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (ev), el->visible);
      gtk_button_set_icon_name (GTK_BUTTON (ev), el->visible ? "view-reveal-symbolic" : "view-conceal-symbolic");
      g_object_set_data (G_OBJECT (ev), "panel", self);
      g_signal_connect_data (ev, "toggled", G_CALLBACK (on_toggle_elem_vis),
                             g_strdup (el->id), free_closure_str, 0);
      gtk_box_append (GTK_BOX (ebox), ev);

      GtkWidget *ek = gtk_toggle_button_new ();
      gtk_widget_add_css_class (ek, "flat");
      gtk_widget_add_css_class (ek, "spline-compact-btn");
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (ek), el->locked);
      gtk_button_set_icon_name (GTK_BUTTON (ek), el->locked ? "changes-prevent-symbolic" : "changes-allow-symbolic");
      g_object_set_data (G_OBJECT (ek), "panel", self);
      g_signal_connect_data (ek, "toggled", G_CALLBACK (on_toggle_elem_lock),
                             g_strdup (el->id), free_closure_str, 0);
      gtk_box_append (GTK_BOX (ebox), ek);

      gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (erow), ebox);
      gtk_list_box_append (self->list, erow);
      if (g_hash_table_contains (self->selection, el->id))
        gtk_list_box_select_row (self->list, GTK_LIST_BOX_ROW (erow));
    }
  }
  self->updating = FALSE;
}
