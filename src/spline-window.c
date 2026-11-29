#include "spline-window.h"

#include <math.h>
#include "spline-application.h"
#include "spline-dialogs.h"
#include "spline-io.h"
#include "spline-preferences.h"

#define MAX_RECENT_FILES 8

struct _SplineWindow {
  AdwApplicationWindow parent_instance;

  GPtrArray *recent_paths; /* char* */
  GPtrArray *clipboard_elements; /* SplineElement* */

  AdwTabOverview *tab_overview;
  AdwTabView *tab_view;
  AdwWindowTitle *window_title;
  AdwSplitButton *open_btn;
  GtkToggleButton *sidebar_btn;
  GtkToggleButton *xml_btn;
  GtkButton *zoom_pct_btn;
  GtkLabel *info_dims_label;
  GtkLabel *info_layers_label;
  GtkLabel *info_zoom_label;
  GtkLabel *info_bg_label;
  GtkLabel *info_path_label;
};

G_DEFINE_FINAL_TYPE (SplineWindow, spline_window, ADW_TYPE_APPLICATION_WINDOW)

static SplinePreferences *
get_app_prefs (SplineWindow *self)
{
  GtkApplication *app = gtk_window_get_application (GTK_WINDOW (self));
  if (!app) {
    GApplication *def = g_application_get_default ();
    if (GTK_IS_APPLICATION (def)) app = GTK_APPLICATION (def);
  }
  if (SPLINE_IS_APPLICATION (app))
    return spline_application_get_preferences (SPLINE_APPLICATION (app));
  return NULL;
}

static SplineCanvasPage *
get_active_page (SplineWindow *self)
{
  AdwTabPage *tab = adw_tab_view_get_selected_page (self->tab_view);
  if (!tab) return NULL;
  GtkWidget *ch = adw_tab_page_get_child (tab);
  return SPLINE_IS_CANVAS_PAGE (ch) ? SPLINE_CANVAS_PAGE (ch) : NULL;
}

/* ============================================================================
 * Recent Files (~/.local/state/spline/recent.ini)
 * ============================================================================ */

static char *
recent_state_path (void)
{
  return g_build_filename (g_get_user_state_dir (), "spline", "recent.ini", NULL);
}

static void
refresh_recent_menu (SplineWindow *self)
{
  g_autoptr (GMenu) menu = g_menu_new ();
  if (self->recent_paths->len == 0) {
    g_autoptr (GMenuItem) it = g_menu_item_new ("No Recent SVGs", NULL);
    g_menu_append_item (menu, it);
  } else {
    g_autoptr (GMenu) sec = g_menu_new ();
    for (guint i = 0; i < self->recent_paths->len; i++) {
      const char *p = g_ptr_array_index (self->recent_paths, i);
      g_autofree char *base = g_path_get_basename (p);
      g_autoptr (GMenuItem) it = g_menu_item_new (base, NULL);
      g_menu_item_set_action_and_target_value (it, "win.open-recent", g_variant_new_string (p));
      g_menu_append_item (sec, it);
    }
    g_menu_append_section (menu, "Recent SVGs", G_MENU_MODEL (sec));
  }
  adw_split_button_set_menu_model (self->open_btn, G_MENU_MODEL (menu));
}

static void
load_recent_files (SplineWindow *self)
{
  g_autofree char *p = recent_state_path ();
  g_autoptr (GKeyFile) kf = g_key_file_new ();
  if (!g_key_file_load_from_file (kf, p, G_KEY_FILE_NONE, NULL)) return;
  gsize len = 0;
  g_auto (GStrv) entries = g_key_file_get_string_list (kf, "Recent", "Paths", &len, NULL);
  if (!entries) return;
  for (gsize i = 0; i < len && self->recent_paths->len < MAX_RECENT_FILES; i++) {
    if (g_file_test (entries[i], G_FILE_TEST_EXISTS))
      g_ptr_array_add (self->recent_paths, g_strdup (entries[i]));
  }
}

static void
record_recent_file (SplineWindow *self, GFile *file)
{
  g_autofree char *path = g_file_get_path (file);
  if (!path) return;
  for (guint i = 0; i < self->recent_paths->len; i++) {
    if (g_strcmp0 (g_ptr_array_index (self->recent_paths, i), path) == 0) {
      g_ptr_array_remove_index (self->recent_paths, i);
      break;
    }
  }
  g_ptr_array_insert (self->recent_paths, 0, g_strdup (path));
  while (self->recent_paths->len > MAX_RECENT_FILES)
    g_ptr_array_remove_index (self->recent_paths, self->recent_paths->len - 1);

  g_autofree char *sf = recent_state_path ();
  g_autofree char *dir = g_path_get_dirname (sf);
  g_mkdir_with_parents (dir, 0755);
  g_autoptr (GKeyFile) kf = g_key_file_new ();
  g_key_file_set_string_list (kf, "Recent", "Paths",
                              (const char *const *) self->recent_paths->pdata,
                              self->recent_paths->len);
  g_key_file_save_to_file (kf, sf, NULL);
  refresh_recent_menu (self);
}

/* ============================================================================
 * Sync State
 * ============================================================================ */

static void
update_tab_metadata (AdwTabPage *tab, SplineCanvasPage *page)
{
  g_autofree char *title = spline_canvas_page_dup_title (page);
  adw_tab_page_set_title (tab, title);
  SplineDocument *doc = spline_canvas_page_get_document (page);
  GFile *f = spline_document_get_file (doc);
  g_autofree char *tip = f ? g_file_get_parse_name (f) : g_strdup ("Untitled.svg");
  adw_tab_page_set_tooltip (tab, tip);
}

void
spline_window_sync_state (SplineWindow *self)
{
  AdwTabPage *tab = adw_tab_view_get_selected_page (self->tab_view);
  SplineCanvasPage *page = get_active_page (self);
  if (!tab || !page) {
    adw_window_title_set_title (self->window_title, SPLINE_APP_NAME);
    adw_window_title_set_subtitle (self->window_title, "");
    return;
  }

  update_tab_metadata (tab, page);
  g_autofree char *title = spline_canvas_page_dup_title (page);
  g_autofree char *sub = spline_canvas_page_dup_subtitle (page);
  adw_window_title_set_title (self->window_title, title);
  adw_window_title_set_subtitle (self->window_title, sub);

  SplineCanvas *canvas = spline_canvas_page_get_canvas (page);
  SplineDocument *doc = spline_canvas_page_get_document (page);
  int pct = (int) lround (spline_canvas_get_zoom (canvas) * 100.0);
  g_autofree char *zstr = g_strdup_printf ("%d%%", pct);
  g_autofree char *dstr = g_strdup_printf ("%.0f × %.0f px", doc->width, doc->height);
  g_autofree char *lstr = g_strdup_printf ("%u", doc->layers->len);
  GFile *f = spline_document_get_file (doc);
  g_autofree char *pstr = f ? g_file_get_parse_name (f) : NULL;

  gtk_button_set_label (self->zoom_pct_btn, zstr);
  gtk_label_set_text (self->info_dims_label, dstr);
  gtk_label_set_text (self->info_layers_label, lstr);
  gtk_label_set_text (self->info_zoom_label, zstr);
  gtk_label_set_text (self->info_bg_label,
                      g_strcmp0 (doc->background, "transparent") == 0 ? "Transparent" : doc->background);
  gtk_label_set_text (self->info_path_label, pstr ? pstr : "Not saved yet");

  GAction *grid_act = g_action_map_lookup_action (G_ACTION_MAP (self), "toggle-grid");
  if (grid_act)
    g_simple_action_set_state (G_SIMPLE_ACTION (grid_act), g_variant_new_boolean (doc->show_grid));
  GAction *snap_act = g_action_map_lookup_action (G_ACTION_MAP (self), "toggle-snap");
  if (snap_act)
    g_simple_action_set_state (G_SIMPLE_ACTION (snap_act),
                               g_variant_new_boolean (doc->snap_to_grid || doc->snap_to_objects));

  gtk_toggle_button_set_active (self->sidebar_btn, spline_canvas_page_get_sidebar_visible (page));
  gtk_toggle_button_set_active (self->xml_btn, spline_canvas_page_get_xml_mode (page));
}

/* ============================================================================
 * File Open / Save / Export / Import
 * ============================================================================ */

static GListModel *
build_svg_filters (void)
{
  GListStore *store = g_list_store_new (GTK_TYPE_FILE_FILTER);
  g_autoptr (GtkFileFilter) svg = gtk_file_filter_new ();
  gtk_file_filter_set_name (svg, "SVG Vector Images (*.svg)");
  gtk_file_filter_add_mime_type (svg, "image/svg+xml");
  gtk_file_filter_add_pattern (svg, "*.svg");
  g_list_store_append (store, svg);
  g_autoptr (GtkFileFilter) all = gtk_file_filter_new ();
  gtk_file_filter_set_name (all, "All Files");
  gtk_file_filter_add_pattern (all, "*");
  g_list_store_append (store, all);
  return G_LIST_MODEL (store);
}

static void
on_open_finish (GObject *src, GAsyncResult *res, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  g_autoptr (GFile) f = gtk_file_dialog_open_finish (GTK_FILE_DIALOG (src), res, NULL);
  if (f) spline_window_open_file (self, f);
}

static void
prompt_open_file (SplineWindow *self)
{
  g_autoptr (GtkFileDialog) fd = gtk_file_dialog_new ();
  gtk_file_dialog_set_title (fd, "Open SVG File");
  g_autoptr (GListModel) flts = build_svg_filters ();
  gtk_file_dialog_set_filters (fd, flts);
  gtk_file_dialog_open (fd, GTK_WINDOW (self), NULL, on_open_finish, self);
}

void
spline_window_open_file (SplineWindow *self, GFile *file)
{
  g_autoptr (GError) err = NULL;
  SplineDocument *doc = spline_io_import_svg_file (file, &err);
  if (!doc) {
    AdwDialog *dlg = adw_alert_dialog_new ("Could Not Open SVG", err ? err->message : "Unknown error");
    adw_alert_dialog_add_response (ADW_ALERT_DIALOG (dlg), "ok", "OK");
    adw_dialog_present (dlg, GTK_WIDGET (self));
    return;
  }
  record_recent_file (self, file);

  SplineCanvasPage *cur = get_active_page (self);
  if (cur) {
    SplineDocument *cd = spline_canvas_page_get_document (cur);
    if (cd && !cd->modified && !spline_document_get_file (cd) &&
        !spline_document_can_undo (cd) && cd->layers->len == 1 &&
        ((SplineLayer *) g_ptr_array_index (cd->layers, 0))->children->len == 0) {
      spline_canvas_page_set_document (cur, doc, TRUE);
      spline_window_sync_state (self);
      return;
    }
  }
  spline_window_add_new_tab (self, doc);
}

typedef struct {
  SplineWindow *win;
  SplineCanvasPage *page;
} SaveCtx;

static void
write_svg_to_file (SplineWindow *self, SplineCanvasPage *page, GFile *file)
{
  SplineDocument *doc = spline_canvas_page_get_document (page);
  g_autofree char *path = g_file_get_path (file);
  g_autoptr (GFile) target = NULL;
  if (path && !g_str_has_suffix (path, ".svg") && !g_str_has_suffix (path, ".SVG")) {
    g_autofree char *p2 = g_strdup_printf ("%s.svg", path);
    target = g_file_new_for_path (p2);
  } else {
    target = g_object_ref (file);
  }
  g_autoptr (GError) err = NULL;
  if (!spline_io_save_svg_file (doc, target, &err)) {
    spline_canvas_page_toast (page, err ? err->message : "Save failed");
    return;
  }
  spline_document_set_file (doc, target);
  doc->modified = FALSE;
  record_recent_file (self, target);
  spline_window_sync_state (self);
  g_autofree char *base = g_file_get_basename (target);
  g_autofree char *msg = g_strdup_printf ("Saved %s", base);
  spline_canvas_page_toast (page, msg);
}

static void
on_save_dialog_finish (GObject *src, GAsyncResult *res, gpointer user_data)
{
  SaveCtx *ctx = user_data;
  g_autoptr (GFile) f = gtk_file_dialog_save_finish (GTK_FILE_DIALOG (src), res, NULL);
  if (f) write_svg_to_file (ctx->win, ctx->page, f);
  g_free (ctx);
}

static void
save_page (SplineWindow *self, SplineCanvasPage *page, gboolean force_as)
{
  if (spline_canvas_page_get_xml_mode (page) && !spline_canvas_page_apply_xml (page, FALSE))
    return;
  SplineDocument *doc = spline_canvas_page_get_document (page);
  GFile *cur_file = spline_document_get_file (doc);
  if (cur_file && !force_as) {
    write_svg_to_file (self, page, cur_file);
    return;
  }
  g_autoptr (GtkFileDialog) fd = gtk_file_dialog_new ();
  gtk_file_dialog_set_title (fd, "Save SVG File");
  g_autofree char *init_name = cur_file ? g_file_get_basename (cur_file) : g_strdup ("Untitled.svg");
  gtk_file_dialog_set_initial_name (fd, init_name);
  g_autoptr (GListModel) flts = build_svg_filters ();
  gtk_file_dialog_set_filters (fd, flts);

  SaveCtx *ctx = g_new0 (SaveCtx, 1);
  ctx->win = self;
  ctx->page = page;
  gtk_file_dialog_save (fd, GTK_WINDOW (self), NULL, on_save_dialog_finish, ctx);
}

static void
on_import_layer_finish (GObject *src, GAsyncResult *res, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  g_autoptr (GFile) f = gtk_file_dialog_open_finish (GTK_FILE_DIALOG (src), res, NULL);
  if (!f) return;
  SplineCanvasPage *page = get_active_page (self);
  if (!page) return;
  g_autoptr (GError) err = NULL;
  SplineDocument *imp = spline_io_import_svg_file (f, &err);
  if (!imp) {
    spline_canvas_page_toast (page, err ? err->message : "Import failed");
    return;
  }
  SplineDocument *doc = spline_canvas_page_get_document (page);
  spline_document_push_undo (doc, "Import SVG", NULL);
  g_autofree char *base = g_file_get_basename (f);
  SplineLayer *lyr = spline_document_add_layer (doc, base);
  for (guint li = 0; li < imp->layers->len; li++) {
    SplineLayer *src_lyr = g_ptr_array_index (imp->layers, li);
    for (guint ei = 0; ei < src_lyr->children->len; ei++) {
      SplineElement *el = spline_element_copy (g_ptr_array_index (src_lyr->children, ei));
      spline_document_add_element (doc, el, lyr->id);
    }
  }
  spline_document_free (imp);
  spline_canvas_page_sync_controls (page);
  gtk_widget_queue_draw (GTK_WIDGET (spline_canvas_page_get_canvas (page)));
  spline_window_sync_state (self);
}

/* ============================================================================
 * Named Actions
 * ============================================================================ */

static gboolean
handle_text_edit_op (GtkWidget *widget, const char *op)
{
  if (!widget || !op) return FALSE;

  if (GTK_IS_TEXT_VIEW (widget)) {
    GtkTextBuffer *buf = gtk_text_view_get_buffer (GTK_TEXT_VIEW (widget));
    GdkClipboard *cb = gtk_widget_get_clipboard (widget);
    gboolean editable = gtk_text_view_get_editable (GTK_TEXT_VIEW (widget));

    if (g_strcmp0 (op, "undo") == 0) {
      if (editable && gtk_text_buffer_get_can_undo (buf))
        gtk_text_buffer_undo (buf);
      return TRUE;
    }
    if (g_strcmp0 (op, "redo") == 0) {
      if (editable && gtk_text_buffer_get_can_redo (buf))
        gtk_text_buffer_redo (buf);
      return TRUE;
    }
    if (g_strcmp0 (op, "cut") == 0) {
      gtk_text_buffer_cut_clipboard (buf, cb, editable);
      return TRUE;
    }
    if (g_strcmp0 (op, "copy") == 0) {
      gtk_text_buffer_copy_clipboard (buf, cb);
      return TRUE;
    }
    if (g_strcmp0 (op, "paste") == 0) {
      gtk_text_buffer_paste_clipboard (buf, cb, NULL, editable);
      return TRUE;
    }
    if (g_strcmp0 (op, "delete") == 0) {
      if (editable)
        gtk_text_buffer_delete_selection (buf, TRUE, TRUE);
      return TRUE;
    }
    if (g_strcmp0 (op, "select-all") == 0) {
      GtkTextIter s, e;
      gtk_text_buffer_get_bounds (buf, &s, &e);
      gtk_text_buffer_select_range (buf, &s, &e);
      return TRUE;
    }
    return FALSE;
  }

  if (GTK_IS_EDITABLE (widget)) {
    GtkEditable *ed = GTK_EDITABLE (widget);
    GtkEditable *del = gtk_editable_get_delegate (ed);
    GtkWidget *target = (del && GTK_IS_WIDGET (del)) ? GTK_WIDGET (del) : widget;

    if (g_strcmp0 (op, "undo") == 0) {
      gtk_widget_activate_action (target, "text.undo", NULL);
      return TRUE;
    }
    if (g_strcmp0 (op, "redo") == 0) {
      gtk_widget_activate_action (target, "text.redo", NULL);
      return TRUE;
    }
    if (g_strcmp0 (op, "cut") == 0) {
      gtk_widget_activate_action (target, "clipboard.cut", NULL);
      return TRUE;
    }
    if (g_strcmp0 (op, "copy") == 0) {
      gtk_widget_activate_action (target, "clipboard.copy", NULL);
      return TRUE;
    }
    if (g_strcmp0 (op, "paste") == 0) {
      gtk_widget_activate_action (target, "clipboard.paste", NULL);
      return TRUE;
    }
    if (g_strcmp0 (op, "delete") == 0) {
      gtk_editable_delete_selection (ed);
      return TRUE;
    }
    if (g_strcmp0 (op, "select-all") == 0) {
      gtk_editable_select_region (ed, 0, -1);
      return TRUE;
    }
    return FALSE;
  }

  return FALSE;
}

static void
run_edit_op (SplineWindow *self, const char *op)
{
  SplineCanvasPage *page = get_active_page (self);
  if (!page) return;

  GtkWidget *focus = gtk_window_get_focus (GTK_WINDOW (self));
  if (focus && (GTK_IS_TEXT_VIEW (focus) || GTK_IS_EDITABLE (focus))) {
    if (handle_text_edit_op (focus, op))
      return;
    if (spline_canvas_page_get_xml_mode (page))
      return;
  } else if (spline_canvas_page_get_xml_mode (page)) {
    handle_text_edit_op (GTK_WIDGET (spline_canvas_page_get_xml_view (page)), op);
    return;
  }

  SplineCanvas *canvas = spline_canvas_page_get_canvas (page);
  SplineDocument *doc = spline_canvas_page_get_document (page);
  GHashTable *sel = spline_canvas_get_selection (canvas);

  if (g_strcmp0 (op, "undo") == 0) {
    g_autofree char *lbl = spline_document_undo (doc);
    if (lbl) {
      spline_canvas_clear_selection (canvas);
      spline_canvas_page_sync_controls (page);
      spline_window_sync_state (self);
    }
  } else if (g_strcmp0 (op, "redo") == 0) {
    g_autofree char *lbl = spline_document_redo (doc);
    if (lbl) {
      spline_canvas_clear_selection (canvas);
      spline_canvas_page_sync_controls (page);
      spline_window_sync_state (self);
    }
  } else if (g_strcmp0 (op, "copy") == 0 || g_strcmp0 (op, "cut") == 0) {
    if (g_hash_table_size (sel) == 0) return;
    g_ptr_array_set_size (self->clipboard_elements, 0);
    for (guint li = 0; li < doc->layers->len; li++) {
      const SplineLayer *l = g_ptr_array_index (doc->layers, li);
      for (guint ei = 0; ei < l->children->len; ei++) {
        const SplineElement *el = g_ptr_array_index (l->children, ei);
        if (g_hash_table_contains (sel, el->id))
          g_ptr_array_add (self->clipboard_elements, spline_element_copy (el));
      }
    }
    if (g_strcmp0 (op, "cut") == 0) {
      spline_document_push_undo (doc, "Cut", NULL);
      spline_document_remove_elements (doc, sel);
      spline_canvas_clear_selection (canvas);
      spline_canvas_emit_document_changed (canvas);
    } else {
      g_autofree char *m = g_strdup_printf ("Copied %u object(s)", self->clipboard_elements->len);
      spline_canvas_page_toast (page, m);
    }
  } else if (g_strcmp0 (op, "paste") == 0) {
    if (self->clipboard_elements->len == 0) return;
    spline_document_push_undo (doc, "Paste", NULL);
    g_autoptr (GHashTable) nsel = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    for (guint i = 0; i < self->clipboard_elements->len; i++) {
      SplineElement *clone = spline_element_copy (g_ptr_array_index (self->clipboard_elements, i));
      g_free (clone->id);
      clone->id = spline_document_next_id (doc, "obj");
      spline_element_translate (clone, 16.0, 16.0);
      spline_document_add_element (doc, clone, NULL);
      g_hash_table_add (nsel, g_strdup (clone->id));
    }
    spline_canvas_set_selection (canvas, nsel);
    spline_canvas_emit_document_changed (canvas);
  } else if (g_strcmp0 (op, "duplicate") == 0) {
    if (g_hash_table_size (sel) == 0) return;
    spline_document_push_undo (doc, "Duplicate", NULL);
    g_autoptr (GPtrArray) nids = spline_document_duplicate (doc, sel, 16.0, 16.0);
    g_autoptr (GHashTable) nsel = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    for (guint i = 0; i < nids->len; i++)
      g_hash_table_add (nsel, g_strdup (g_ptr_array_index (nids, i)));
    spline_canvas_set_selection (canvas, nsel);
    spline_canvas_emit_document_changed (canvas);
  } else if (g_strcmp0 (op, "delete") == 0) {
    if (g_hash_table_size (sel) == 0) return;
    spline_document_push_undo (doc, "Delete", NULL);
    spline_document_remove_elements (doc, sel);
    spline_canvas_clear_selection (canvas);
    spline_canvas_emit_document_changed (canvas);
  } else if (g_strcmp0 (op, "select-all") == 0) {
    g_autoptr (GHashTable) all = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    for (guint li = 0; li < doc->layers->len; li++) {
      const SplineLayer *l = g_ptr_array_index (doc->layers, li);
      if (!l->visible || l->locked) continue;
      for (guint ei = 0; ei < l->children->len; ei++) {
        const SplineElement *el = g_ptr_array_index (l->children, ei);
        if (el->visible && !el->locked)
          g_hash_table_add (all, g_strdup (el->id));
      }
    }
    spline_canvas_set_selection (canvas, all);
  } else if (g_strcmp0 (op, "group") == 0) {
    if (g_hash_table_size (sel) < 2) return;
    spline_document_push_undo (doc, "Group", NULL);
    SplineElement *grp = spline_document_group (doc, sel);
    if (grp) {
      spline_canvas_select_single (canvas, grp->id);
      spline_canvas_emit_document_changed (canvas);
    }
  } else if (g_strcmp0 (op, "ungroup") == 0) {
    GHashTableIter it; gpointer k;
    g_hash_table_iter_init (&it, sel);
    g_autoptr (GPtrArray) gids = g_ptr_array_new_with_free_func (g_free);
    while (g_hash_table_iter_next (&it, &k, NULL)) {
      const SplineElement *el = spline_document_find_element (doc, (const char *) k);
      if (el && el->type == SPLINE_ELEM_GROUP)
        g_ptr_array_add (gids, g_strdup (el->id));
    }
    if (gids->len == 0) return;
    spline_document_push_undo (doc, "Ungroup", NULL);
    g_autoptr (GHashTable) nsel = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    for (guint i = 0; i < gids->len; i++) {
      g_autoptr (GPtrArray) rel = spline_document_ungroup (doc, g_ptr_array_index (gids, i));
      for (guint j = 0; j < rel->len; j++)
        g_hash_table_add (nsel, g_strdup (g_ptr_array_index (rel, j)));
    }
    spline_canvas_set_selection (canvas, nsel);
    spline_canvas_emit_document_changed (canvas);
  } else if (g_strcmp0 (op, "to-path") == 0) {
    if (g_hash_table_size (sel) == 0) return;
    spline_document_push_undo (doc, "Convert to Path", NULL);
    g_autoptr (GPtrArray) conv = spline_document_convert_to_path (doc, sel);
    if (conv->len > 0) {
      g_autoptr (GHashTable) nsel = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
      for (guint i = 0; i < conv->len; i++)
        g_hash_table_add (nsel, g_strdup (g_ptr_array_index (conv, i)));
      spline_canvas_set_selection (canvas, nsel);
      spline_canvas_emit_document_changed (canvas);
    }
  } else if (g_strcmp0 (op, "bring-front") == 0) {
    spline_document_push_undo (doc, "Bring to Front", NULL);
    if (spline_document_z_order (doc, sel, "front")) spline_canvas_emit_document_changed (canvas);
  } else if (g_strcmp0 (op, "raise") == 0) {
    spline_document_push_undo (doc, "Raise", NULL);
    if (spline_document_z_order (doc, sel, "up")) spline_canvas_emit_document_changed (canvas);
  } else if (g_strcmp0 (op, "lower") == 0) {
    spline_document_push_undo (doc, "Lower", NULL);
    if (spline_document_z_order (doc, sel, "down")) spline_canvas_emit_document_changed (canvas);
  } else if (g_strcmp0 (op, "send-back") == 0) {
    spline_document_push_undo (doc, "Send to Back", NULL);
    if (spline_document_z_order (doc, sel, "back")) spline_canvas_emit_document_changed (canvas);
  } else if (g_str_has_prefix (op, "align-")) {
    const char *mode = op + 6;
    if (g_strcmp0 (mode, "center-h") == 0) mode = "center_h";
    else if (g_strcmp0 (mode, "center-v") == 0) mode = "center_v";
    spline_document_push_undo (doc, "Align", NULL);
    if (spline_document_align (doc, sel, mode)) spline_canvas_emit_document_changed (canvas);
  }
}

/* ============================================================================
 * Window Actions & Popovers (Theme Circles + Zoom Row matching Paint!)
 * ============================================================================ */

static void on_new_doc_cb (double w, double h, const char *bg, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  spline_window_add_new_tab (self, spline_document_new (w, h, bg));
}

static void on_resize_cb (double w, double h, const char *bg, double grid, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  SplineCanvasPage *page = get_active_page (self);
  if (!page) return;
  SplineDocument *doc = spline_canvas_page_get_document (page);
  spline_document_push_undo (doc, "Canvas Properties", NULL);
  doc->width = w; doc->height = h;
  g_free (doc->background); doc->background = g_strdup (bg);
  doc->grid_size = grid;
  doc->modified = TRUE;
  spline_canvas_page_sync_controls (page);
  gtk_widget_queue_draw (GTK_WIDGET (spline_canvas_page_get_canvas (page)));
  spline_window_sync_state (self);
}

static void on_exported_cb (const char *path, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  SplineCanvasPage *page = get_active_page (self);
  if (page) {
    g_autofree char *b = g_path_get_basename (path);
    g_autofree char *m = g_strdup_printf ("Exported %s", b);
    spline_canvas_page_toast (page, m);
  }
}

static void act_new_tab (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{ spline_dialog_new_preset (GTK_WIDGET (d), on_new_doc_cb, d); }

static void act_open (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{ prompt_open_file (SPLINE_WINDOW (d)); }

static void act_open_recent (GSimpleAction *a G_GNUC_UNUSED, GVariant *param, gpointer d)
{
  g_autoptr (GFile) f = g_file_new_for_path (g_variant_get_string (param, NULL));
  spline_window_open_file (SPLINE_WINDOW (d), f);
}

static void act_import_layer (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  g_autoptr (GtkFileDialog) fd = gtk_file_dialog_new ();
  gtk_file_dialog_set_title (fd, "Import SVG into Layer");
  g_autoptr (GListModel) flts = build_svg_filters ();
  gtk_file_dialog_set_filters (fd, flts);
  gtk_file_dialog_open (fd, GTK_WINDOW (self), NULL, on_import_layer_finish, self);
}

static void act_save (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  SplineCanvasPage *page = get_active_page (self);
  if (page) save_page (self, page, FALSE);
}

static void act_save_as (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  SplineCanvasPage *page = get_active_page (self);
  if (page) save_page (self, page, TRUE);
}

static void act_export_png (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  SplineCanvasPage *page = get_active_page (self);
  if (!page) return;
  if (spline_canvas_page_get_xml_mode (page) && !spline_canvas_page_apply_xml (page, FALSE))
    return;
  spline_dialog_export_png (GTK_WIDGET (self), spline_canvas_page_get_document (page), on_exported_cb, self);
}

static void act_resize_canvas (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  SplineCanvasPage *page = get_active_page (self);
  if (page) spline_dialog_resize_canvas (GTK_WIDGET (self), spline_canvas_page_get_document (page), on_resize_cb, self);
}

static void act_close_tab (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  AdwTabPage *tab = adw_tab_view_get_selected_page (self->tab_view);
  if (tab) adw_tab_view_close_page (self->tab_view, tab);
}

static void act_tab_overview (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  adw_tab_overview_set_open (self->tab_overview, !adw_tab_overview_get_open (self->tab_overview));
}

static void act_zoom_in (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineCanvasPage *pg = get_active_page (SPLINE_WINDOW (d));
  if (pg) { SplineCanvas *c = spline_canvas_page_get_canvas (pg); spline_canvas_set_zoom (c, spline_canvas_get_zoom (c) * 1.25); }
}

static void act_zoom_out (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineCanvasPage *pg = get_active_page (SPLINE_WINDOW (d));
  if (pg) { SplineCanvas *c = spline_canvas_page_get_canvas (pg); spline_canvas_set_zoom (c, spline_canvas_get_zoom (c) / 1.25); }
}

static void act_zoom_100 (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineCanvasPage *pg = get_active_page (SPLINE_WINDOW (d));
  if (pg) spline_canvas_set_zoom (spline_canvas_page_get_canvas (pg), 1.0);
}

static void act_zoom_fit (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineCanvasPage *pg = get_active_page (SPLINE_WINDOW (d));
  if (pg) spline_canvas_zoom_to_fit (spline_canvas_page_get_canvas (pg));
}

static void act_toggle_grid_state (GSimpleAction *act, GVariant *state, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  gboolean v = g_variant_get_boolean (state);
  g_simple_action_set_state (act, state);
  SplineCanvasPage *pg = get_active_page (self);
  if (pg) {
    spline_canvas_page_get_document (pg)->show_grid = v;
    spline_canvas_page_sync_controls (pg);
    gtk_widget_queue_draw (GTK_WIDGET (spline_canvas_page_get_canvas (pg)));
  }
}

static void act_toggle_snap_state (GSimpleAction *act, GVariant *state, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  gboolean v = g_variant_get_boolean (state);
  g_simple_action_set_state (act, state);
  SplineCanvasPage *pg = get_active_page (self);
  if (pg) {
    SplineDocument *doc = spline_canvas_page_get_document (pg);
    doc->snap_to_grid = v;
    doc->snap_to_objects = v;
    spline_canvas_page_sync_controls (pg);
  }
}

static void act_toggle_sidebar (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  SplineCanvasPage *pg = get_active_page (self);
  if (pg) {
    spline_canvas_page_set_sidebar_visible (pg, !spline_canvas_page_get_sidebar_visible (pg));
    spline_window_sync_state (self);
  }
}

static void act_toggle_xml (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  SplineCanvasPage *pg = get_active_page (self);
  if (pg) {
    spline_canvas_page_set_xml_mode (pg, !spline_canvas_page_get_xml_mode (pg));
    spline_window_sync_state (self);
  }
}

static void
act_toggle_toolbar_state (GSimpleAction *act, GVariant *state, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  gboolean v = g_variant_get_boolean (state);
  g_simple_action_set_state (act, state);
  SplinePreferences *prefs = get_app_prefs (self);
  if (prefs) {
    prefs->show_toolbar = v;
    spline_preferences_save (prefs);
  }
  int n = adw_tab_view_get_n_pages (self->tab_view);
  for (int i = 0; i < n; i++) {
    GtkWidget *ch = adw_tab_page_get_child (adw_tab_view_get_nth_page (self->tab_view, i));
    if (SPLINE_IS_CANVAS_PAGE (ch))
      spline_canvas_page_set_osd_visible (SPLINE_CANVAS_PAGE (ch), v);
  }
}

static void
act_toggle_fullscreen (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  GtkWindow *win = GTK_WINDOW (d);
  if (gtk_window_is_fullscreen (win)) gtk_window_unfullscreen (win);
  else gtk_window_fullscreen (win);
}

static void
act_set_tool (GSimpleAction *act, GVariant *p G_GNUC_UNUSED, gpointer d)
{
  SplineWindow *self = SPLINE_WINDOW (d);
  SplineCanvasPage *pg = get_active_page (self);
  if (!pg) return;
  const char *name = g_action_get_name (G_ACTION (act));
  static const struct { const char *act_name; SplineToolId tid; } tool_map[] = {
    { "tool-select",       SPLINE_TOOL_SELECT },
    { "tool-node",         SPLINE_TOOL_NODE },
    { "tool-rect",         SPLINE_TOOL_RECT },
    { "tool-rounded-rect", SPLINE_TOOL_ROUNDED_RECT },
    { "tool-ellipse",      SPLINE_TOOL_ELLIPSE },
    { "tool-line",         SPLINE_TOOL_LINE },
    { "tool-polyline",     SPLINE_TOOL_POLYLINE },
    { "tool-polygon",      SPLINE_TOOL_POLYGON },
    { "tool-star",         SPLINE_TOOL_STAR },
    { "tool-pen",          SPLINE_TOOL_PEN },
    { "tool-pencil",       SPLINE_TOOL_PENCIL },
    { "tool-text",         SPLINE_TOOL_TEXT },
    { "tool-eyedropper",   SPLINE_TOOL_EYEDROPPER },
    { "tool-pan",          SPLINE_TOOL_PAN },
  };
  for (gsize i = 0; i < G_N_ELEMENTS (tool_map); i++) {
    if (g_strcmp0 (name, tool_map[i].act_name) == 0) {
      spline_canvas_set_active_tool (spline_canvas_page_get_canvas (pg), tool_map[i].tid);
      return;
    }
  }
}

static void act_simple_edit (GSimpleAction *act, GVariant *p G_GNUC_UNUSED, gpointer d)
{ run_edit_op (SPLINE_WINDOW (d), g_action_get_name (G_ACTION (act))); }

static void
on_menu_theme_changed (const SplinePreferences *prefs, gpointer user_data G_GNUC_UNUSED)
{
  spline_preferences_apply_theme (prefs);
  spline_preferences_save (prefs);
}

static GtkWidget *
build_primary_menu (SplineWindow *self)
{
  g_autoptr (GMenu) menu = g_menu_new ();

  g_autoptr (GMenu) sec_theme = g_menu_new ();
  g_autoptr (GMenuItem) theme_item = g_menu_item_new (NULL, NULL);
  g_menu_item_set_attribute (theme_item, "custom", "s", "theme");
  g_menu_append_item (sec_theme, theme_item);
  g_menu_append_section (menu, NULL, G_MENU_MODEL (sec_theme));

  g_autoptr (GMenu) sec_zoom = g_menu_new ();
  g_autoptr (GMenuItem) zoom_item = g_menu_item_new (NULL, NULL);
  g_menu_item_set_attribute (zoom_item, "custom", "s", "zoom");
  g_menu_append_item (sec_zoom, zoom_item);
  g_menu_append_section (menu, NULL, G_MENU_MODEL (sec_zoom));

  g_autoptr (GMenu) sec_file = g_menu_new ();
  g_menu_append (sec_file, "New Window", "app.new-window");
  g_menu_append (sec_file, "Save", "win.save");
  g_menu_append (sec_file, "Save As…", "win.save-as");
  g_menu_append (sec_file, "Export PNG…", "win.export-png");
  g_menu_append_section (menu, NULL, G_MENU_MODEL (sec_file));

  g_autoptr (GMenu) sec_subs = g_menu_new ();

  g_autoptr (GMenu) edit_sub = g_menu_new ();
  g_menu_append (edit_sub, "Undo", "win.undo");
  g_menu_append (edit_sub, "Redo", "win.redo");
  g_menu_append (edit_sub, "Cut", "win.cut");
  g_menu_append (edit_sub, "Copy", "win.copy");
  g_menu_append (edit_sub, "Paste", "win.paste");
  g_menu_append (edit_sub, "Duplicate", "win.duplicate");
  g_menu_append (edit_sub, "Delete", "win.delete");
  g_menu_append (edit_sub, "Select All", "win.select-all");
  g_menu_append (edit_sub, "Group", "win.group");
  g_menu_append (edit_sub, "Ungroup", "win.ungroup");
  g_menu_append (edit_sub, "Convert to Path", "win.to-path");
  g_menu_append_submenu (sec_subs, "Edit", G_MENU_MODEL (edit_sub));

  g_autoptr (GMenu) canvas_sub = g_menu_new ();
  g_autoptr (GMenu) canvas_props_sec = g_menu_new ();
  g_menu_append (canvas_props_sec, "Canvas Properties…", "win.resize-canvas");
  g_menu_append_section (canvas_sub, NULL, G_MENU_MODEL (canvas_props_sec));
  g_autoptr (GMenu) canvas_ord_sec = g_menu_new ();
  g_menu_append (canvas_ord_sec, "Bring to Front", "win.bring-front");
  g_menu_append (canvas_ord_sec, "Raise", "win.raise");
  g_menu_append (canvas_ord_sec, "Lower", "win.lower");
  g_menu_append (canvas_ord_sec, "Send to Back", "win.send-back");
  g_menu_append_section (canvas_sub, NULL, G_MENU_MODEL (canvas_ord_sec));
  g_autoptr (GMenu) canvas_lyr_sec = g_menu_new ();
  g_menu_append (canvas_lyr_sec, "Import SVG into Layer…", "win.import-layer");
  g_menu_append_section (canvas_sub, "Layers", G_MENU_MODEL (canvas_lyr_sec));
  g_menu_append_submenu (sec_subs, "Canvas", G_MENU_MODEL (canvas_sub));

  g_autoptr (GMenu) view_sub = g_menu_new ();
  g_menu_append (view_sub, "Fit to Window", "win.zoom-fit");
  g_menu_append (view_sub, "Show Grid", "win.toggle-grid");
  g_menu_append (view_sub, "Snap to Grid & Objects", "win.toggle-snap");
  g_menu_append (view_sub, "Floating Toolbar", "win.toggle-toolbar");
  g_menu_append (view_sub, "Properties & Layers", "win.toggle-sidebar");
  g_menu_append (view_sub, "Live SVG XML", "win.toggle-xml");
  g_menu_append (view_sub, "Full Screen", "win.toggle-fullscreen");
  g_menu_append_submenu (sec_subs, "View", G_MENU_MODEL (view_sub));

  g_menu_append_section (menu, NULL, G_MENU_MODEL (sec_subs));

  g_autoptr (GMenu) sec_app = g_menu_new ();
  g_menu_append (sec_app, "Preferences", "app.preferences");
  g_menu_append (sec_app, "Keyboard Shortcuts", "app.shortcuts");
  g_menu_append (sec_app, "About Spline", "app.about");
  g_menu_append_section (menu, NULL, G_MENU_MODEL (sec_app));

  GtkWidget *pop = gtk_popover_menu_new_from_model (G_MENU_MODEL (menu));

  /* Theme selector custom child */
  SplinePreferences *prefs = get_app_prefs (self);
  if (prefs) {
    GtkWidget *tsel = spline_theme_selector_new (prefs, on_menu_theme_changed, self);
    gtk_popover_menu_add_child (GTK_POPOVER_MENU (pop), tsel, "theme");
  }

  /* Zoom row custom child (just like Paint!) */
  GtkWidget *zrow = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_add_css_class (zrow, "spline-menu-zoom-row");
  gtk_widget_set_halign (zrow, GTK_ALIGN_CENTER);
  GtkWidget *zout = gtk_button_new_from_icon_name ("zoom-out-symbolic");
  gtk_widget_add_css_class (zout, "circular");
  gtk_widget_add_css_class (zout, "flat");
  gtk_widget_set_tooltip_text (zout, "Zoom Out (Ctrl+-)");
  gtk_actionable_set_action_name (GTK_ACTIONABLE (zout), "win.zoom-out");
  self->zoom_pct_btn = GTK_BUTTON (gtk_button_new_with_label ("100%"));
  gtk_widget_add_css_class (GTK_WIDGET (self->zoom_pct_btn), "flat");
  gtk_widget_add_css_class (GTK_WIDGET (self->zoom_pct_btn), "spline-zoom-label");
  gtk_widget_set_tooltip_text (GTK_WIDGET (self->zoom_pct_btn), "Zoom 100% (Ctrl+1)");
  gtk_actionable_set_action_name (GTK_ACTIONABLE (self->zoom_pct_btn), "win.zoom-100");
  GtkWidget *zin = gtk_button_new_from_icon_name ("zoom-in-symbolic");
  gtk_widget_add_css_class (zin, "circular");
  gtk_widget_add_css_class (zin, "flat");
  gtk_widget_set_tooltip_text (zin, "Zoom In (Ctrl++)");
  gtk_actionable_set_action_name (GTK_ACTIONABLE (zin), "win.zoom-in");
  gtk_box_append (GTK_BOX (zrow), zout);
  gtk_box_append (GTK_BOX (zrow), GTK_WIDGET (self->zoom_pct_btn));
  gtk_box_append (GTK_BOX (zrow), zin);
  gtk_popover_menu_add_child (GTK_POPOVER_MENU (pop), zrow, "zoom");

  return pop;
}

static GtkWidget *
build_info_popover (SplineWindow *self)
{
  GtkWidget *pop = gtk_popover_new ();
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
  gtk_widget_add_css_class (box, "spline-info-grid");
  gtk_widget_set_margin_top (box, 10);
  gtk_widget_set_margin_bottom (box, 10);
  gtk_widget_set_margin_start (box, 12);
  gtk_widget_set_margin_end (box, 12);

  GtkWidget *heading = gtk_label_new ("Canvas Properties");
  gtk_widget_add_css_class (heading, "heading");
  gtk_widget_set_halign (heading, GTK_ALIGN_START);
  gtk_box_append (GTK_BOX (box), heading);

  GtkWidget *grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 18);

  const char *keys[5] = { "Dimensions", "Layers", "Zoom", "Background", "Location" };
  GtkLabel **targets[5] = {
    &self->info_dims_label, &self->info_layers_label, &self->info_zoom_label,
    &self->info_bg_label, &self->info_path_label
  };
  for (int i = 0; i < 5; i++) {
    GtkWidget *kl = gtk_label_new (keys[i]);
    gtk_widget_add_css_class (kl, "spline-dim-label");
    gtk_widget_set_halign (kl, GTK_ALIGN_START);
    *targets[i] = GTK_LABEL (gtk_label_new ("—"));
    gtk_widget_set_halign (GTK_WIDGET (*targets[i]), GTK_ALIGN_END);
    gtk_widget_set_hexpand (GTK_WIDGET (*targets[i]), TRUE);
    gtk_label_set_selectable (*targets[i], TRUE);
    gtk_grid_attach (GTK_GRID (grid), kl, 0, i, 1, 1);
    gtk_grid_attach (GTK_GRID (grid), GTK_WIDGET (*targets[i]), 1, i, 1, 1);
  }
  gtk_label_set_max_width_chars (self->info_path_label, 28);
  gtk_label_set_ellipsize (self->info_path_label, PANGO_ELLIPSIZE_END);
  gtk_box_append (GTK_BOX (box), grid);

  GtkWidget *rbtn = gtk_button_new_with_label ("Canvas Properties…");
  gtk_actionable_set_action_name (GTK_ACTIONABLE (rbtn), "win.resize-canvas");
  g_signal_connect_swapped (rbtn, "clicked", G_CALLBACK (gtk_popover_popdown), pop);
  gtk_box_append (GTK_BOX (box), rbtn);
  gtk_popover_set_child (GTK_POPOVER (pop), box);
  return pop;
}

static void
on_sidebar_btn_toggled (GtkToggleButton *btn, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  SplineCanvasPage *pg = get_active_page (self);
  if (pg) spline_canvas_page_set_sidebar_visible (pg, gtk_toggle_button_get_active (btn));
}

static void
on_xml_btn_toggled (GtkToggleButton *btn, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  SplineCanvasPage *pg = get_active_page (self);
  if (pg) spline_canvas_page_set_xml_mode (pg, gtk_toggle_button_get_active (btn));
}

static GtkWidget *
build_header_bar (SplineWindow *self)
{
  GtkWidget *hb = adw_header_bar_new ();
  self->window_title = ADW_WINDOW_TITLE (adw_window_title_new ("Untitled.svg", "800 × 600 px · 100%"));
  adw_header_bar_set_title_widget (ADW_HEADER_BAR (hb), GTK_WIDGET (self->window_title));

  self->open_btn = ADW_SPLIT_BUTTON (adw_split_button_new ());
  adw_split_button_set_label (self->open_btn, "Open");
  gtk_widget_set_tooltip_text (GTK_WIDGET (self->open_btn), "Open SVG (Ctrl+O)");
  adw_split_button_set_dropdown_tooltip (self->open_btn, "Recent SVGs");
  g_signal_connect_swapped (self->open_btn, "clicked", G_CALLBACK (prompt_open_file), self);
  refresh_recent_menu (self);
  adw_header_bar_pack_start (ADW_HEADER_BAR (hb), GTK_WIDGET (self->open_btn));

  GtkWidget *new_btn = gtk_button_new_from_icon_name ("tab-new-symbolic");
  gtk_widget_set_tooltip_text (new_btn, "New Canvas (Ctrl+N)");
  gtk_actionable_set_action_name (GTK_ACTIONABLE (new_btn), "win.new-tab");
  adw_header_bar_pack_start (ADW_HEADER_BAR (hb), new_btn);

  GtkWidget *menu_btn = gtk_menu_button_new ();
  gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (menu_btn), "open-menu-symbolic");
  gtk_menu_button_set_primary (GTK_MENU_BUTTON (menu_btn), TRUE);
  gtk_widget_set_tooltip_text (menu_btn, "Main Menu");
  gtk_menu_button_set_popover (GTK_MENU_BUTTON (menu_btn), build_primary_menu (self));
  adw_header_bar_pack_end (ADW_HEADER_BAR (hb), menu_btn);

  GtkWidget *ov_btn = gtk_button_new_from_icon_name ("view-grid-symbolic");
  gtk_widget_set_tooltip_text (ov_btn, "Tab Overview");
  gtk_actionable_set_action_name (GTK_ACTIONABLE (ov_btn), "win.tab-overview");
  adw_header_bar_pack_end (ADW_HEADER_BAR (hb), ov_btn);

  GtkWidget *info_btn = gtk_menu_button_new ();
  gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (info_btn), "info-outline-symbolic");
  gtk_widget_set_tooltip_text (info_btn, "Canvas Details");
  gtk_menu_button_set_popover (GTK_MENU_BUTTON (info_btn), build_info_popover (self));
  adw_header_bar_pack_end (ADW_HEADER_BAR (hb), info_btn);

  self->sidebar_btn = GTK_TOGGLE_BUTTON (gtk_toggle_button_new ());
  gtk_button_set_icon_name (GTK_BUTTON (self->sidebar_btn), "layers-symbolic");
  gtk_widget_set_tooltip_text (GTK_WIDGET (self->sidebar_btn), "Properties & Layers (Ctrl+L)");
  gtk_toggle_button_set_active (self->sidebar_btn, FALSE);
  g_signal_connect (self->sidebar_btn, "toggled", G_CALLBACK (on_sidebar_btn_toggled), self);
  adw_header_bar_pack_end (ADW_HEADER_BAR (hb), GTK_WIDGET (self->sidebar_btn));

  self->xml_btn = GTK_TOGGLE_BUTTON (gtk_toggle_button_new ());
  gtk_button_set_icon_name (GTK_BUTTON (self->xml_btn), "xml-code-symbolic");
  gtk_widget_set_tooltip_text (GTK_WIDGET (self->xml_btn), "Live SVG XML Source (F12)");
  g_signal_connect (self->xml_btn, "toggled", G_CALLBACK (on_xml_btn_toggled), self);
  adw_header_bar_pack_end (ADW_HEADER_BAR (hb), GTK_WIDGET (self->xml_btn));

  return hb;
}

/* ============================================================================
 * Tab Management, Drag-Drop & Close Confirmation
 * ============================================================================ */

static void
on_page_state_changed (SplineCanvasPage *page G_GNUC_UNUSED, gpointer user_data)
{
  spline_window_sync_state (SPLINE_WINDOW (user_data));
}

static void
on_page_action_requested (SplineCanvasPage *page G_GNUC_UNUSED, const char *act, gpointer user_data)
{
  run_edit_op (SPLINE_WINDOW (user_data), act);
}

static void
on_tab_attached (AdwTabView *v G_GNUC_UNUSED, AdwTabPage *tp, int pos G_GNUC_UNUSED, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  GtkWidget *ch = adw_tab_page_get_child (tp);
  if (SPLINE_IS_CANVAS_PAGE (ch)) {
    g_signal_connect (ch, "state-changed", G_CALLBACK (on_page_state_changed), self);
    g_signal_connect (ch, "action-requested", G_CALLBACK (on_page_action_requested), self);
    update_tab_metadata (tp, SPLINE_CANVAS_PAGE (ch));
  }
  spline_window_sync_state (self);
}

static void
on_tab_detached (AdwTabView *v G_GNUC_UNUSED, AdwTabPage *tp, int pos G_GNUC_UNUSED, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  GtkWidget *ch = adw_tab_page_get_child (tp);
  if (SPLINE_IS_CANVAS_PAGE (ch)) {
    g_signal_handlers_disconnect_by_func (ch, G_CALLBACK (on_page_state_changed), self);
    g_signal_handlers_disconnect_by_func (ch, G_CALLBACK (on_page_action_requested), self);
  }
  spline_window_sync_state (self);
}

typedef struct {
  SplineWindow *win;
  AdwTabPage *tab;
} CloseTabCtx;

static void
on_close_tab_resp (GObject *src, GAsyncResult *res, gpointer user_data)
{
  CloseTabCtx *ctx = user_data;
  const char *choice = adw_alert_dialog_choose_finish (ADW_ALERT_DIALOG (src), res);
  if (g_strcmp0 (choice, "discard") == 0) {
    adw_tab_view_close_page_finish (ctx->win->tab_view, ctx->tab, TRUE);
  } else if (g_strcmp0 (choice, "save") == 0) {
    SplineCanvasPage *pg = SPLINE_CANVAS_PAGE (adw_tab_page_get_child (ctx->tab));
    save_page (ctx->win, pg, FALSE);
    adw_tab_view_close_page_finish (ctx->win->tab_view, ctx->tab,
                                    !spline_document_get_modified (spline_canvas_page_get_document (pg)));
  } else {
    adw_tab_view_close_page_finish (ctx->win->tab_view, ctx->tab, FALSE);
  }
  g_free (ctx);
}

static gboolean
on_close_page (AdwTabView *view, AdwTabPage *tab, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  SplineCanvasPage *pg = SPLINE_CANVAS_PAGE (adw_tab_page_get_child (tab));
  if (!spline_document_get_modified (spline_canvas_page_get_document (pg))) {
    adw_tab_view_close_page_finish (view, tab, TRUE);
    return GDK_EVENT_STOP;
  }
  CloseTabCtx *ctx = g_new0 (CloseTabCtx, 1);
  ctx->win = self;
  ctx->tab = tab;
  AdwDialog *dlg = adw_alert_dialog_new ("Save Changes?", "This SVG drawing has unsaved changes.");
  adw_alert_dialog_add_responses (ADW_ALERT_DIALOG (dlg),
                                  "cancel", "Cancel",
                                  "discard", "Discard",
                                  "save", "Save", NULL);
  adw_alert_dialog_set_response_appearance (ADW_ALERT_DIALOG (dlg), "discard", ADW_RESPONSE_DESTRUCTIVE);
  adw_alert_dialog_set_response_appearance (ADW_ALERT_DIALOG (dlg), "save", ADW_RESPONSE_SUGGESTED);
  adw_alert_dialog_choose (ADW_ALERT_DIALOG (dlg), GTK_WIDGET (self), NULL, on_close_tab_resp, ctx);
  return GDK_EVENT_STOP;
}

static gboolean
on_files_dropped (GtkDropTarget *t G_GNUC_UNUSED, const GValue *val, double x G_GNUC_UNUSED, double y G_GNUC_UNUSED, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  if (!G_VALUE_HOLDS (val, GDK_TYPE_FILE_LIST)) return FALSE;
  GdkFileList *fl = g_value_get_boxed (val);
  GSList *files = fl ? gdk_file_list_get_files (fl) : NULL;
  for (GSList *l = files; l; l = l->next) {
    if (G_IS_FILE (l->data)) spline_window_open_file (self, G_FILE (l->data));
  }
  g_slist_free (files);
  return TRUE;
}

static AdwTabPage *
on_overview_create_tab (AdwTabOverview *ov G_GNUC_UNUSED, gpointer user_data)
{
  return spline_window_add_new_tab (SPLINE_WINDOW (user_data), NULL);
}

static void
on_selected_page_changed (GObject *o G_GNUC_UNUSED, GParamSpec *p G_GNUC_UNUSED, gpointer user_data)
{
  spline_window_sync_state (SPLINE_WINDOW (user_data));
}

static void
on_win_close_resp (GObject *src, GAsyncResult *res, gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  const char *choice = adw_alert_dialog_choose_finish (ADW_ALERT_DIALOG (src), res);
  if (g_strcmp0 (choice, "discard") == 0) {
    spline_window_save_window_state (self);
    int n = adw_tab_view_get_n_pages (self->tab_view);
    for (int i = 0; i < n; i++) {
      SplineCanvasPage *pg = SPLINE_CANVAS_PAGE (adw_tab_page_get_child (adw_tab_view_get_nth_page (self->tab_view, i)));
      spline_canvas_page_get_document (pg)->modified = FALSE;
    }
    gtk_window_destroy (GTK_WINDOW (self));
  }
}

static gboolean
on_win_close_request (GtkWindow *win, gpointer user_data G_GNUC_UNUSED)
{
  SplineWindow *self = SPLINE_WINDOW (win);
  gboolean dirty = FALSE;
  int n = adw_tab_view_get_n_pages (self->tab_view);
  for (int i = 0; i < n; i++) {
    SplineCanvasPage *pg = SPLINE_CANVAS_PAGE (adw_tab_page_get_child (adw_tab_view_get_nth_page (self->tab_view, i)));
    if (spline_document_get_modified (spline_canvas_page_get_document (pg))) { dirty = TRUE; break; }
  }
  if (!dirty) {
    spline_window_save_window_state (self);
    return FALSE;
  }
  AdwDialog *dlg = adw_alert_dialog_new ("Discard Unsaved Changes?",
                                         "One or more SVG tabs have unsaved changes.");
  adw_alert_dialog_add_responses (ADW_ALERT_DIALOG (dlg), "cancel", "Cancel", "discard", "Discard All", NULL);
  adw_alert_dialog_set_response_appearance (ADW_ALERT_DIALOG (dlg), "discard", ADW_RESPONSE_DESTRUCTIVE);
  adw_alert_dialog_choose (ADW_ALERT_DIALOG (dlg), GTK_WIDGET (self), NULL, on_win_close_resp, self);
  return TRUE;
}

static gboolean
on_win_key_pressed (GtkEventControllerKey *ctrl G_GNUC_UNUSED,
                    guint keyval,
                    guint keycode G_GNUC_UNUSED,
                    GdkModifierType state,
                    gpointer user_data)
{
  SplineWindow *self = SPLINE_WINDOW (user_data);
  GtkWidget *focus = gtk_window_get_focus (GTK_WINDOW (self));
  if (focus && (GTK_IS_EDITABLE (focus) || GTK_IS_TEXT_VIEW (focus)))
    return FALSE;

  SplinePreferences *prefs = get_app_prefs (self);
  if (!prefs) return FALSE;
  const char *aid = spline_preferences_match_local_keybind (prefs, keyval, state);
  if (!aid) return FALSE;

  if (g_str_has_prefix (aid, "win.")) {
    const char *name = aid + 4;
    if (g_action_map_lookup_action (G_ACTION_MAP (self), name)) {
      g_action_group_activate_action (G_ACTION_GROUP (self), name, NULL);
      return TRUE;
    }
  } else if (g_str_has_prefix (aid, "app.")) {
    GtkApplication *app = gtk_window_get_application (GTK_WINDOW (self));
    const char *name = aid + 4;
    if (app && g_action_map_lookup_action (G_ACTION_MAP (app), name)) {
      g_action_group_activate_action (G_ACTION_GROUP (app), name, NULL);
      return TRUE;
    }
  }
  return FALSE;
}

static void
spline_window_finalize (GObject *object)
{
  SplineWindow *self = SPLINE_WINDOW (object);
  g_clear_pointer (&self->recent_paths, g_ptr_array_unref);
  g_clear_pointer (&self->clipboard_elements, g_ptr_array_unref);
  G_OBJECT_CLASS (spline_window_parent_class)->finalize (object);
}

static void
spline_window_class_init (SplineWindowClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = spline_window_finalize;
}

static void
spline_window_init (SplineWindow *self)
{
  self->recent_paths = g_ptr_array_new_with_free_func (g_free);
  self->clipboard_elements = g_ptr_array_new_with_free_func ((GDestroyNotify) spline_element_free);
  load_recent_files (self);

  gtk_window_set_title (GTK_WINDOW (self), SPLINE_APP_NAME);
  gtk_window_set_icon_name (GTK_WINDOW (self), SPLINE_APP_ID);
  gtk_window_set_default_size (GTK_WINDOW (self), SPLINE_DEFAULT_WINDOW_WIDTH, SPLINE_DEFAULT_WINDOW_HEIGHT);
  gtk_widget_set_size_request (GTK_WIDGET (self), 480, 360);

  static const GActionEntry win_actions[] = {
    { "new-tab", act_new_tab, NULL, NULL, NULL, { 0 } },
    { "open", act_open, NULL, NULL, NULL, { 0 } },
    { "open-recent", act_open_recent, "s", NULL, NULL, { 0 } },
    { "import-layer", act_import_layer, NULL, NULL, NULL, { 0 } },
    { "save", act_save, NULL, NULL, NULL, { 0 } },
    { "save-as", act_save_as, NULL, NULL, NULL, { 0 } },
    { "export-png", act_export_png, NULL, NULL, NULL, { 0 } },
    { "resize-canvas", act_resize_canvas, NULL, NULL, NULL, { 0 } },
    { "close-tab", act_close_tab, NULL, NULL, NULL, { 0 } },
    { "tab-overview", act_tab_overview, NULL, NULL, NULL, { 0 } },
    { "zoom-in", act_zoom_in, NULL, NULL, NULL, { 0 } },
    { "zoom-out", act_zoom_out, NULL, NULL, NULL, { 0 } },
    { "zoom-100", act_zoom_100, NULL, NULL, NULL, { 0 } },
    { "zoom-fit", act_zoom_fit, NULL, NULL, NULL, { 0 } },
    { "toggle-grid", NULL, NULL, "false", act_toggle_grid_state, { 0 } },
    { "toggle-snap", NULL, NULL, "true", act_toggle_snap_state, { 0 } },
    { "toggle-toolbar", NULL, NULL, "true", act_toggle_toolbar_state, { 0 } },
    { "toggle-fullscreen", act_toggle_fullscreen, NULL, NULL, NULL, { 0 } },
    { "toggle-sidebar", act_toggle_sidebar, NULL, NULL, NULL, { 0 } },
    { "toggle-xml", act_toggle_xml, NULL, NULL, NULL, { 0 } },
    { "tool-select", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-node", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-rect", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-rounded-rect", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-ellipse", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-line", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-polyline", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-polygon", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-star", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-pen", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-pencil", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-text", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-eyedropper", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "tool-pan", act_set_tool, NULL, NULL, NULL, { 0 } },
    { "undo", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "redo", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "cut", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "copy", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "paste", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "duplicate", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "delete", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "select-all", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "group", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "ungroup", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "to-path", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "bring-front", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "raise", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "lower", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "send-back", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "align-left", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "align-center-h", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "align-right", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "align-top", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "align-center-v", act_simple_edit, NULL, NULL, NULL, { 0 } },
    { "align-bottom", act_simple_edit, NULL, NULL, NULL, { 0 } },
  };
  g_action_map_add_action_entries (G_ACTION_MAP (self), win_actions, G_N_ELEMENTS (win_actions), self);

  self->tab_view = ADW_TAB_VIEW (adw_tab_view_new ());
  g_signal_connect (self->tab_view, "notify::selected-page", G_CALLBACK (on_selected_page_changed), self);
  g_signal_connect (self->tab_view, "close-page", G_CALLBACK (on_close_page), self);
  g_signal_connect (self->tab_view, "page-attached", G_CALLBACK (on_tab_attached), self);
  g_signal_connect (self->tab_view, "page-detached", G_CALLBACK (on_tab_detached), self);

  GtkWidget *tv = adw_toolbar_view_new ();
  adw_toolbar_view_set_top_bar_style (ADW_TOOLBAR_VIEW (tv), ADW_TOOLBAR_RAISED_BORDER);
  adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (tv), build_header_bar (self));

  GtkWidget *tab_bar = GTK_WIDGET (adw_tab_bar_new ());
  adw_tab_bar_set_view (ADW_TAB_BAR (tab_bar), self->tab_view);
  adw_tab_bar_set_autohide (ADW_TAB_BAR (tab_bar), TRUE);
  adw_tab_bar_set_expand_tabs (ADW_TAB_BAR (tab_bar), TRUE);
  adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (tv), tab_bar);
  adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (tv), GTK_WIDGET (self->tab_view));

  self->tab_overview = ADW_TAB_OVERVIEW (adw_tab_overview_new ());
  adw_tab_overview_set_view (self->tab_overview, self->tab_view);
  adw_tab_overview_set_enable_new_tab (self->tab_overview, TRUE);
  adw_tab_overview_set_child (self->tab_overview, tv);
  g_signal_connect (self->tab_overview, "create-tab", G_CALLBACK (on_overview_create_tab), self);

  adw_application_window_set_content (ADW_APPLICATION_WINDOW (self), GTK_WIDGET (self->tab_overview));

  GtkDropTarget *drop = gtk_drop_target_new (GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);
  g_signal_connect (drop, "drop", G_CALLBACK (on_files_dropped), self);
  gtk_widget_add_controller (GTK_WIDGET (self->tab_overview), GTK_EVENT_CONTROLLER (drop));

  GtkEventController *win_key = gtk_event_controller_key_new ();
  g_signal_connect (win_key, "key-pressed", G_CALLBACK (on_win_key_pressed), self);
  gtk_widget_add_controller (GTK_WIDGET (self), win_key);

  g_signal_connect (self, "close-request", G_CALLBACK (on_win_close_request), NULL);

  SplinePreferences *prefs = get_app_prefs (self);
  if (prefs) {
    GAction *tact = g_action_map_lookup_action (G_ACTION_MAP (self), "toggle-toolbar");
    if (tact)
      g_simple_action_set_state (G_SIMPLE_ACTION (tact), g_variant_new_boolean (prefs->show_toolbar));
  }
}

SplineWindow *
spline_window_new_empty (AdwApplication *app)
{
  return g_object_new (SPLINE_TYPE_WINDOW, "application", app, NULL);
}

SplineWindow *
spline_window_new (AdwApplication *app)
{
  SplineWindow *self = spline_window_new_empty (app);
  spline_window_add_new_tab (self, NULL);
  return self;
}

AdwTabPage *
spline_window_add_new_tab (SplineWindow *self, SplineDocument *doc)
{
  SplinePreferences *prefs = get_app_prefs (self);
  if (!doc) {
    double w = prefs ? (double) prefs->default_width : 800.0;
    double h = prefs ? (double) prefs->default_height : 600.0;
    const char *bg = (prefs && prefs->default_background) ? prefs->default_background : "transparent";
    doc = spline_document_new (w, h, bg);
    if (prefs) {
      doc->default_style.stroke.width = prefs->default_stroke_width;
      doc->show_grid = prefs->show_grid_default;
      doc->snap_to_grid = prefs->snap_to_objects;
      doc->snap_to_objects = prefs->snap_to_objects;
    }
  }
  SplineCanvasPage *page = spline_canvas_page_new (doc);
  if (prefs) {
    spline_canvas_page_set_osd_visible (page, prefs->show_toolbar);
    if (!prefs->fit_canvas_on_startup)
      spline_canvas_set_zoom (spline_canvas_page_get_canvas (page), 1.0);
  }
  AdwTabPage *tab = adw_tab_view_append (self->tab_view, GTK_WIDGET (page));
  adw_tab_view_set_selected_page (self->tab_view, tab);
  return tab;
}

AdwTabView *
spline_window_get_tab_view (SplineWindow *self)
{
  return self->tab_view;
}

void
spline_window_save_window_state (SplineWindow *self)
{
  SplinePreferences *prefs = get_app_prefs (self);
  if (!prefs) return;
  gboolean maxed = gtk_window_is_maximized (GTK_WINDOW (self));
  prefs->last_window_maximized = maxed;
  if (!maxed) {
    int w = 0, h = 0;
    gtk_window_get_default_size (GTK_WINDOW (self), &w, &h);
    if (w >= 480 && h >= 360) {
      prefs->last_window_width = w;
      prefs->last_window_height = h;
    }
  }
  spline_preferences_save (prefs);
}

void
spline_window_apply_startup_sizing (SplineWindow *self)
{
  SplinePreferences *prefs = get_app_prefs (self);
  if (!prefs) {
    gtk_window_set_default_size (GTK_WINDOW (self), SPLINE_DEFAULT_WINDOW_WIDTH, SPLINE_DEFAULT_WINDOW_HEIGHT);
    return;
  }

  switch (prefs->startup_window_mode) {
    case SPLINE_WINDOW_SIZE_REMEMBER:
      if (prefs->last_window_maximized) {
        gtk_window_set_default_size (GTK_WINDOW (self),
                                     prefs->last_window_width >= 480 ? prefs->last_window_width : SPLINE_DEFAULT_WINDOW_WIDTH,
                                     prefs->last_window_height >= 360 ? prefs->last_window_height : SPLINE_DEFAULT_WINDOW_HEIGHT);
        gtk_window_maximize (GTK_WINDOW (self));
      } else if (prefs->last_window_width >= 480 && prefs->last_window_height >= 360) {
        gtk_window_set_default_size (GTK_WINDOW (self), prefs->last_window_width, prefs->last_window_height);
      } else {
        gtk_window_set_default_size (GTK_WINDOW (self), SPLINE_DEFAULT_WINDOW_WIDTH, SPLINE_DEFAULT_WINDOW_HEIGHT);
      }
      break;
    case SPLINE_WINDOW_SIZE_FIT_CANVAS: {
      SplineCanvasPage *pg = get_active_page (self);
      SplineDocument *doc = pg ? spline_canvas_page_get_document (pg) : NULL;
      if (doc) {
        int w = CLAMP ((int) lround (doc->width + 120.0), 560, 1280);
        int h = CLAMP ((int) lround (doc->height + 160.0), 420, 880);
        gtk_window_set_default_size (GTK_WINDOW (self), w, h);
      } else {
        gtk_window_set_default_size (GTK_WINDOW (self), SPLINE_DEFAULT_WINDOW_WIDTH, SPLINE_DEFAULT_WINDOW_HEIGHT);
      }
      break;
    }
    case SPLINE_WINDOW_SIZE_DEFAULT:
    default:
      gtk_window_set_default_size (GTK_WINDOW (self), SPLINE_DEFAULT_WINDOW_WIDTH, SPLINE_DEFAULT_WINDOW_HEIGHT);
      break;
  }
}

void
spline_window_apply_preferences (SplineWindow *self)
{
  SplinePreferences *prefs = get_app_prefs (self);
  if (!prefs) return;

  GAction *tact = g_action_map_lookup_action (G_ACTION_MAP (self), "toggle-toolbar");
  if (tact)
    g_simple_action_set_state (G_SIMPLE_ACTION (tact), g_variant_new_boolean (prefs->show_toolbar));

  int n = adw_tab_view_get_n_pages (self->tab_view);
  for (int i = 0; i < n; i++) {
    GtkWidget *ch = adw_tab_page_get_child (adw_tab_view_get_nth_page (self->tab_view, i));
    if (SPLINE_IS_CANVAS_PAGE (ch))
      spline_canvas_page_set_osd_visible (SPLINE_CANVAS_PAGE (ch), prefs->show_toolbar);
  }
}
