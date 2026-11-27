#include "spline-dialogs.h"

#include <math.h>
#include "spline-io.h"

typedef struct {
  const char *label;
  double w;
  double h;
  const char *bg;
} NewPreset;

static const NewPreset PRESETS[] = {
  { "Default Canvas (800 × 600)",     800.0,  600.0,  "transparent" },
  { "Square Illustration (800 × 800)", 800.0, 800.0,  "#ffffff" },
  { "HD Landscape (1280 × 720)",      1280.0, 720.0,  "#ffffff" },
  { "GNOME App Icon (128 × 128)",     128.0,  128.0,  "transparent" },
  { "Symbolic Icon (16 × 16)",        16.0,   16.0,   "transparent" },
  { "Banner (1200 × 400)",            1200.0, 400.0,  "#ffffff" },
  { "A4 Portrait (794 × 1123)",       794.0,  1123.0, "#ffffff" },
};

typedef struct {
  AdwDialog *dlg;
  AdwComboRow *preset_row;
  AdwSpinRow *w_row;
  AdwSpinRow *h_row;
  AdwComboRow *bg_row;
  SplineNewDocCb cb;
  gpointer user_data;
} NewDlgCtx;

static void
on_new_preset_selected (GObject *o G_GNUC_UNUSED, GParamSpec *p G_GNUC_UNUSED, gpointer user_data)
{
  NewDlgCtx *ctx = user_data;
  guint idx = MIN (adw_combo_row_get_selected (ctx->preset_row), (guint) G_N_ELEMENTS (PRESETS) - 1);
  adw_spin_row_set_value (ctx->w_row, PRESETS[idx].w);
  adw_spin_row_set_value (ctx->h_row, PRESETS[idx].h);
  adw_combo_row_set_selected (ctx->bg_row, g_strcmp0 (PRESETS[idx].bg, "transparent") == 0 ? 0 : 1);
}

static void
on_new_create (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  NewDlgCtx *ctx = user_data;
  static const char *bgs[3] = { "transparent", "#ffffff", "#241f31" };
  guint bi = MIN (adw_combo_row_get_selected (ctx->bg_row), 2u);
  double w = adw_spin_row_get_value (ctx->w_row);
  double h = adw_spin_row_get_value (ctx->h_row);
  if (ctx->cb) ctx->cb (w, h, bgs[bi], ctx->user_data);
  adw_dialog_close (ctx->dlg);
}

void
spline_dialog_new_preset (GtkWidget *parent, SplineNewDocCb cb, gpointer user_data)
{
  AdwDialog *dlg = adw_dialog_new ();
  adw_dialog_set_title (dlg, "New Document");
  adw_dialog_set_content_width (dlg, 400);
  adw_dialog_set_content_height (dlg, 360);

  AdwToolbarView *tv = ADW_TOOLBAR_VIEW (adw_toolbar_view_new ());
  AdwHeaderBar *hb = ADW_HEADER_BAR (adw_header_bar_new ());
  GtkWidget *cancel = gtk_button_new_with_label ("Cancel");
  g_signal_connect_swapped (cancel, "clicked", G_CALLBACK (adw_dialog_close), dlg);
  GtkWidget *create = gtk_button_new_with_label ("Create");
  gtk_widget_add_css_class (create, "suggested-action");
  adw_header_bar_pack_start (hb, cancel);
  adw_header_bar_pack_end (hb, create);
  adw_toolbar_view_add_top_bar (tv, GTK_WIDGET (hb));

  AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());
  AdwPreferencesGroup *grp = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (grp, "Canvas Preset");

  const char *names[G_N_ELEMENTS (PRESETS) + 1];
  for (guint i = 0; i < G_N_ELEMENTS (PRESETS); i++) names[i] = PRESETS[i].label;
  names[G_N_ELEMENTS (PRESETS)] = NULL;

  NewDlgCtx *ctx = g_new0 (NewDlgCtx, 1);
  ctx->dlg = dlg;
  ctx->cb = cb;
  ctx->user_data = user_data;

  ctx->preset_row = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ctx->preset_row), "Preset");
  adw_combo_row_set_model (ctx->preset_row, G_LIST_MODEL (gtk_string_list_new (names)));
  adw_preferences_group_add (grp, GTK_WIDGET (ctx->preset_row));

  ctx->w_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (16, 8192, 10));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ctx->w_row), "Width (px)");
  adw_spin_row_set_value (ctx->w_row, 800);
  adw_preferences_group_add (grp, GTK_WIDGET (ctx->w_row));

  ctx->h_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (16, 8192, 10));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ctx->h_row), "Height (px)");
  adw_spin_row_set_value (ctx->h_row, 600);
  adw_preferences_group_add (grp, GTK_WIDGET (ctx->h_row));

  const char *bgs[] = { "Transparent", "White", "Dark", NULL };
  ctx->bg_row = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ctx->bg_row), "Background");
  adw_combo_row_set_model (ctx->bg_row, G_LIST_MODEL (gtk_string_list_new (bgs)));
  adw_preferences_group_add (grp, GTK_WIDGET (ctx->bg_row));

  g_signal_connect (ctx->preset_row, "notify::selected", G_CALLBACK (on_new_preset_selected), ctx);
  g_signal_connect (create, "clicked", G_CALLBACK (on_new_create), ctx);
  g_object_set_data_full (G_OBJECT (dlg), "ctx", ctx, g_free);

  adw_preferences_page_add (page, grp);
  adw_toolbar_view_set_content (tv, GTK_WIDGET (page));
  adw_dialog_set_child (dlg, GTK_WIDGET (tv));
  adw_dialog_present (dlg, parent);
}

typedef struct {
  AdwDialog *dlg;
  AdwSpinRow *w_row, *h_row, *grid_row;
  AdwComboRow *bg_row;
  SplineResizeCb cb;
  gpointer user_data;
} ResizeDlgCtx;

static void
on_resize_apply (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  ResizeDlgCtx *ctx = user_data;
  static const char *bgs[4] = { "transparent", "#ffffff", "#f6f5f4", "#241f31" };
  guint bi = MIN (adw_combo_row_get_selected (ctx->bg_row), 3u);
  if (ctx->cb)
    ctx->cb (adw_spin_row_get_value (ctx->w_row),
             adw_spin_row_get_value (ctx->h_row),
             bgs[bi],
             adw_spin_row_get_value (ctx->grid_row),
             ctx->user_data);
  adw_dialog_close (ctx->dlg);
}

void
spline_dialog_resize_canvas (GtkWidget *parent, const SplineDocument *doc, SplineResizeCb cb, gpointer user_data)
{
  AdwDialog *dlg = adw_dialog_new ();
  adw_dialog_set_title (dlg, "Canvas Properties");
  adw_dialog_set_content_width (dlg, 380);
  adw_dialog_set_content_height (dlg, 340);

  AdwToolbarView *tv = ADW_TOOLBAR_VIEW (adw_toolbar_view_new ());
  AdwHeaderBar *hb = ADW_HEADER_BAR (adw_header_bar_new ());
  GtkWidget *cancel = gtk_button_new_with_label ("Cancel");
  g_signal_connect_swapped (cancel, "clicked", G_CALLBACK (adw_dialog_close), dlg);
  GtkWidget *apply = gtk_button_new_with_label ("Apply");
  gtk_widget_add_css_class (apply, "suggested-action");
  adw_header_bar_pack_start (hb, cancel);
  adw_header_bar_pack_end (hb, apply);
  adw_toolbar_view_add_top_bar (tv, GTK_WIDGET (hb));

  ResizeDlgCtx *ctx = g_new0 (ResizeDlgCtx, 1);
  ctx->dlg = dlg;
  ctx->cb = cb;
  ctx->user_data = user_data;

  AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());
  AdwPreferencesGroup *grp = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (grp, "Dimensions &amp; Grid");

  ctx->w_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (16, 8192, 10));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ctx->w_row), "Width (px)");
  adw_spin_row_set_value (ctx->w_row, doc->width);
  adw_preferences_group_add (grp, GTK_WIDGET (ctx->w_row));

  ctx->h_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (16, 8192, 10));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ctx->h_row), "Height (px)");
  adw_spin_row_set_value (ctx->h_row, doc->height);
  adw_preferences_group_add (grp, GTK_WIDGET (ctx->h_row));

  const char *bgs[] = { "Transparent", "White", "Light Gray", "Dark", NULL };
  ctx->bg_row = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ctx->bg_row), "Background");
  adw_combo_row_set_model (ctx->bg_row, G_LIST_MODEL (gtk_string_list_new (bgs)));
  guint bgi = 0;
  if (g_ascii_strcasecmp (doc->background, "#ffffff") == 0) bgi = 1;
  else if (g_ascii_strcasecmp (doc->background, "#f6f5f4") == 0) bgi = 2;
  else if (g_ascii_strcasecmp (doc->background, "#241f31") == 0) bgi = 3;
  adw_combo_row_set_selected (ctx->bg_row, bgi);
  adw_preferences_group_add (grp, GTK_WIDGET (ctx->bg_row));

  ctx->grid_row = ADW_SPIN_ROW (adw_spin_row_new_with_range (4, 200, 4));
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ctx->grid_row), "Grid Spacing (px)");
  adw_spin_row_set_value (ctx->grid_row, doc->grid_size);
  adw_preferences_group_add (grp, GTK_WIDGET (ctx->grid_row));

  g_signal_connect (apply, "clicked", G_CALLBACK (on_resize_apply), ctx);
  g_object_set_data_full (G_OBJECT (dlg), "ctx", ctx, g_free);

  adw_preferences_page_add (page, grp);
  adw_toolbar_view_set_content (tv, GTK_WIDGET (page));
  adw_dialog_set_child (dlg, GTK_WIDGET (tv));
  adw_dialog_present (dlg, parent);
}

typedef struct {
  AdwDialog *dlg;
  GtkWidget *parent;
  SplineDocument *doc;
  AdwComboRow *scale_row;
  AdwComboRow *bg_row;
  GtkLabel *size_lbl;
  double scale;
  char *bg;
  SplineExportedCb cb;
  gpointer user_data;
} ExportPngCtx;

static const double EXPORT_SCALES[4] = { 1.0, 2.0, 4.0, 0.5 };

static void
on_export_scale_changed (GObject *o G_GNUC_UNUSED, GParamSpec *p G_GNUC_UNUSED, gpointer user_data)
{
  ExportPngCtx *ctx = user_data;
  double sc = EXPORT_SCALES[MIN (adw_combo_row_get_selected (ctx->scale_row), 3u)];
  g_autofree char *s = g_strdup_printf ("%d × %d px",
                                        (int) lround (ctx->doc->width * sc),
                                        (int) lround (ctx->doc->height * sc));
  gtk_label_set_text (ctx->size_lbl, s);
}

static void
on_png_save_finish (GObject *src, GAsyncResult *res, gpointer user_data)
{
  ExportPngCtx *ctx = user_data;
  g_autoptr (GFile) f = gtk_file_dialog_save_finish (GTK_FILE_DIALOG (src), res, NULL);
  if (f) {
    g_autofree char *path = g_file_get_path (f);
    if (path) {
      g_autoptr (GError) err = NULL;
      if (spline_io_export_png (ctx->doc, path, ctx->scale, ctx->bg, &err) && ctx->cb)
        ctx->cb (path, ctx->user_data);
    }
  }
  g_free (ctx->bg);
  g_free (ctx);
}

static void
on_export_png_clicked (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  ExportPngCtx *ctx = user_data;
  ctx->scale = EXPORT_SCALES[MIN (adw_combo_row_get_selected (ctx->scale_row), 3u)];
  guint bi = adw_combo_row_get_selected (ctx->bg_row);
  ctx->bg = (bi == 0) ? g_strdup (ctx->doc->background) :
            (bi == 1) ? g_strdup ("transparent") : g_strdup ("#ffffff");

  GtkWindow *win = GTK_WINDOW (ctx->parent);
  adw_dialog_close (ctx->dlg);

  g_autoptr (GtkFileDialog) fd = gtk_file_dialog_new ();
  gtk_file_dialog_set_title (fd, "Export PNG Image");
  gtk_file_dialog_set_initial_name (fd, "drawing.png");
  g_autoptr (GtkFileFilter) flt = gtk_file_filter_new ();
  gtk_file_filter_set_name (flt, "PNG Images (*.png)");
  gtk_file_filter_add_mime_type (flt, "image/png");
  g_autoptr (GListStore) store = g_list_store_new (GTK_TYPE_FILE_FILTER);
  g_list_store_append (store, flt);
  gtk_file_dialog_set_filters (fd, G_LIST_MODEL (store));
  gtk_file_dialog_save (fd, win, NULL, on_png_save_finish, ctx);
}

void
spline_dialog_export_png (GtkWidget *parent, SplineDocument *doc, SplineExportedCb cb, gpointer user_data)
{
  AdwDialog *dlg = adw_dialog_new ();
  adw_dialog_set_title (dlg, "Export PNG");
  adw_dialog_set_content_width (dlg, 380);
  adw_dialog_set_content_height (dlg, 300);

  AdwToolbarView *tv = ADW_TOOLBAR_VIEW (adw_toolbar_view_new ());
  AdwHeaderBar *hb = ADW_HEADER_BAR (adw_header_bar_new ());
  GtkWidget *cancel = gtk_button_new_with_label ("Cancel");
  g_signal_connect_swapped (cancel, "clicked", G_CALLBACK (adw_dialog_close), dlg);
  GtkWidget *exp = gtk_button_new_with_label ("Export…");
  gtk_widget_add_css_class (exp, "suggested-action");
  adw_header_bar_pack_start (hb, cancel);
  adw_header_bar_pack_end (hb, exp);
  adw_toolbar_view_add_top_bar (tv, GTK_WIDGET (hb));

  ExportPngCtx *ctx = g_new0 (ExportPngCtx, 1);
  ctx->dlg = dlg;
  ctx->parent = parent;
  ctx->doc = doc;
  ctx->cb = cb;
  ctx->user_data = user_data;

  AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());
  AdwPreferencesGroup *grp = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
  adw_preferences_group_set_title (grp, "PNG Options");

  const char *scales[] = { "1× (Native)", "2× (HiDPI)", "4× (Ultra)", "0.5× (Half)", NULL };
  ctx->scale_row = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ctx->scale_row), "Resolution Scale");
  adw_combo_row_set_model (ctx->scale_row, G_LIST_MODEL (gtk_string_list_new (scales)));
  adw_preferences_group_add (grp, GTK_WIDGET (ctx->scale_row));

  const char *bgs[] = { "Document Default", "Transparent", "White", NULL };
  ctx->bg_row = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (ctx->bg_row), "Background");
  adw_combo_row_set_model (ctx->bg_row, G_LIST_MODEL (gtk_string_list_new (bgs)));
  adw_preferences_group_add (grp, GTK_WIDGET (ctx->bg_row));

  AdwActionRow *sz_row = ADW_ACTION_ROW (adw_action_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (sz_row), "Output Dimensions");
  g_autofree char *s0 = g_strdup_printf ("%d × %d px", (int) lround (doc->width), (int) lround (doc->height));
  ctx->size_lbl = GTK_LABEL (gtk_label_new (s0));
  gtk_widget_add_css_class (GTK_WIDGET (ctx->size_lbl), "dim-label");
  adw_action_row_add_suffix (sz_row, GTK_WIDGET (ctx->size_lbl));
  adw_preferences_group_add (grp, GTK_WIDGET (sz_row));

  g_signal_connect (ctx->scale_row, "notify::selected", G_CALLBACK (on_export_scale_changed), ctx);
  g_signal_connect (exp, "clicked", G_CALLBACK (on_export_png_clicked), ctx);

  adw_preferences_page_add (page, grp);
  adw_toolbar_view_set_content (tv, GTK_WIDGET (page));
  adw_dialog_set_child (dlg, GTK_WIDGET (tv));
  adw_dialog_present (dlg, parent);
}

void
spline_dialog_shortcuts (GtkWidget *parent)
{
  AdwDialog *dlg = adw_dialog_new ();
  adw_dialog_set_title (dlg, "Keyboard Shortcuts");
  adw_dialog_set_content_width (dlg, 460);
  adw_dialog_set_content_height (dlg, 520);

  AdwToolbarView *tv = ADW_TOOLBAR_VIEW (adw_toolbar_view_new ());
  adw_toolbar_view_add_top_bar (tv, adw_header_bar_new ());

  GtkWidget *scroll = gtk_scrolled_window_new ();
  AdwPreferencesPage *page = ADW_PREFERENCES_PAGE (adw_preferences_page_new ());

  typedef struct { const char *desc; const char *keys; } ShortcutItem;
  typedef struct { const char *title; const ShortcutItem *items; int n; } ShortcutSec;

  static const ShortcutItem tools[] = {
    { "Select / Transform", "V" },
    { "Edit Bezier Nodes", "A" },
    { "Rectangle / Rounded Rect", "R / U" },
    { "Ellipse / Circle", "O" },
    { "Line", "L" },
    { "Polygon / Star", "P / S" },
    { "Pen (Bezier Path)", "B" },
    { "Freehand Pencil", "N" },
    { "Text", "T" },
    { "Eyedropper", "I" },
    { "Pan (or hold Space)", "H" },
  };
  static const ShortcutItem edit[] = {
    { "Undo / Redo", "Ctrl+Z / Ctrl+Shift+Z" },
    { "Cut / Copy / Paste", "Ctrl+X / Ctrl+C / Ctrl+V" },
    { "Duplicate", "Ctrl+D" },
    { "Select All", "Ctrl+A" },
    { "Group / Ungroup", "Ctrl+G / Ctrl+Shift+G" },
    { "Delete Selected", "Delete / Backspace" },
    { "Nudge 1 px / 10 px", "Arrows / Shift+Arrows" },
  };
  static const ShortcutItem view[] = {
    { "New / Open / Save", "Ctrl+N / Ctrl+O / Ctrl+S" },
    { "Save As / Export PNG", "Ctrl+Shift+S / Ctrl+Shift+E" },
    { "Zoom In / Out", "Ctrl++ / Ctrl+- or Ctrl+Scroll" },
    { "Zoom to Fit / 100%", "Ctrl+0 / Ctrl+1" },
    { "Toggle Sidebar / XML", "Ctrl+L / F12" },
  };
  const ShortcutSec secs[3] = {
    { "Tools", tools, (int) G_N_ELEMENTS (tools) },
    { "Editing &amp; Arrangement", edit, (int) G_N_ELEMENTS (edit) },
    { "File &amp; View", view, (int) G_N_ELEMENTS (view) },
  };

  for (int s = 0; s < 3; s++) {
    AdwPreferencesGroup *grp = ADW_PREFERENCES_GROUP (adw_preferences_group_new ());
    adw_preferences_group_set_title (grp, secs[s].title);
    for (int i = 0; i < secs[s].n; i++) {
      AdwActionRow *row = ADW_ACTION_ROW (adw_action_row_new ());
      adw_preferences_row_set_title (ADW_PREFERENCES_ROW (row), secs[s].items[i].desc);
      GtkWidget *lbl = gtk_label_new (secs[s].items[i].keys);
      gtk_widget_add_css_class (lbl, "dim-label");
      gtk_widget_add_css_class (lbl, "numeric");
      adw_action_row_add_suffix (row, lbl);
      adw_preferences_group_add (grp, GTK_WIDGET (row));
    }
    adw_preferences_page_add (page, grp);
  }

  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), GTK_WIDGET (page));
  adw_toolbar_view_set_content (tv, scroll);
  adw_dialog_set_child (dlg, GTK_WIDGET (tv));
  adw_dialog_present (dlg, parent);
}
