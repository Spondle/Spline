#include "spline-preferences.h"

#include <math.h>
#include <string.h>

static const SplineKeybindSpec KEYBIND_SPECS[] = {
  /* Tools */
  { "win.tool-select",       "Tools", "Select Tool",              "v", { NULL } },
  { "win.tool-node",         "Tools", "Edit Nodes Tool",          "a", { NULL } },
  { "win.tool-rect",         "Tools", "Rectangle Tool",           "r", { NULL } },
  { "win.tool-rounded-rect", "Tools", "Rounded Rectangle Tool",   "u", { NULL } },
  { "win.tool-ellipse",      "Tools", "Ellipse Tool",             "o", { NULL } },
  { "win.tool-line",         "Tools", "Line Tool",                "l", { NULL } },
  { "win.tool-polyline",     "Tools", "Polyline Tool",            "y", { NULL } },
  { "win.tool-polygon",      "Tools", "Polygon Tool",             "p", { NULL } },
  { "win.tool-star",         "Tools", "Star Tool",                "s", { NULL } },
  { "win.tool-pen",          "Tools", "Pen (Bézier) Tool",        "b", { NULL } },
  { "win.tool-pencil",       "Tools", "Freehand Pencil Tool",     "n", { NULL } },
  { "win.tool-text",         "Tools", "Text Tool",                "t", { NULL } },
  { "win.tool-eyedropper",   "Tools", "Eyedropper Tool",          "i", { NULL } },
  { "win.tool-pan",          "Tools", "Pan Tool",                 "h", { NULL } },

  /* Canvas & Layers */
  { "win.undo",           "Canvas &amp; Layers", "Undo",                       "<Primary>z",        { NULL } },
  { "win.redo",           "Canvas &amp; Layers", "Redo",                       "<Primary><Shift>z", { "<Primary>y", NULL } },
  { "win.toggle-sidebar", "Canvas &amp; Layers", "Toggle Properties &amp; Layers", "<Primary>l",    { NULL } },
  { "win.toggle-xml",     "Canvas &amp; Layers", "Toggle Live SVG XML",        "F12",               { NULL } },
  { "win.toggle-grid",    "Canvas &amp; Layers", "Toggle Grid",                "",                  { NULL } },
  { "win.toggle-snap",    "Canvas &amp; Layers", "Toggle Snap",                "",                  { NULL } },
  { "win.resize-canvas",  "Canvas &amp; Layers", "Canvas Properties",          "",                  { NULL } },

  /* Selection & Arrange */
  { "win.select-all",  "Selection &amp; Arrange", "Select All",      "<Primary>a",        { NULL } },
  { "win.copy",        "Selection &amp; Arrange", "Copy",            "<Primary>c",        { NULL } },
  { "win.cut",         "Selection &amp; Arrange", "Cut",             "<Primary>x",        { NULL } },
  { "win.paste",       "Selection &amp; Arrange", "Paste",           "<Primary>v",        { NULL } },
  { "win.duplicate",   "Selection &amp; Arrange", "Duplicate",       "<Primary>d",        { NULL } },
  { "win.delete",      "Selection &amp; Arrange", "Delete Selected", "",                  { NULL } },
  { "win.group",       "Selection &amp; Arrange", "Group",           "<Primary>g",        { NULL } },
  { "win.ungroup",     "Selection &amp; Arrange", "Ungroup",         "<Primary><Shift>g", { NULL } },
  { "win.to-path",     "Selection &amp; Arrange", "Convert to Path", "",                  { NULL } },
  { "win.bring-front", "Selection &amp; Arrange", "Bring to Front",  "",                  { NULL } },
  { "win.send-back",   "Selection &amp; Arrange", "Send to Back",    "",                  { NULL } },

  /* View */
  { "win.zoom-in",           "View", "Zoom In",                 "<Primary>plus",  { "<Primary>equal", "<Primary>KP_Add", NULL } },
  { "win.zoom-out",          "View", "Zoom Out",                "<Primary>minus", { "<Primary>KP_Subtract", NULL } },
  { "win.zoom-fit",          "View", "Fit Canvas to Window",    "<Primary>0",     { "<Primary>KP_0", NULL } },
  { "win.zoom-100",          "View", "Zoom 100%",               "<Primary>1",     { "<Primary>KP_1", NULL } },
  { "win.toggle-toolbar",    "View", "Toggle Floating Toolbar", "F9",             { NULL } },
  { "win.toggle-fullscreen", "View", "Fullscreen",              "F11",            { NULL } },

  /* Files & Tabs */
  { "win.new-tab",      "Files &amp; Tabs", "New Canvas Tab",     "<Primary>n",        { NULL } },
  { "app.new-window",   "Files &amp; Tabs", "New Window",         "<Primary><Shift>n", { NULL } },
  { "win.open",         "Files &amp; Tabs", "Open SVG",           "<Primary>o",        { NULL } },
  { "win.save",         "Files &amp; Tabs", "Save",               "<Primary>s",        { NULL } },
  { "win.save-as",      "Files &amp; Tabs", "Save As",            "<Primary><Shift>s", { NULL } },
  { "win.export-png",   "Files &amp; Tabs", "Export PNG",         "<Primary><Shift>e", { NULL } },
  { "win.close-tab",    "Files &amp; Tabs", "Close Tab",          "<Primary>w",        { NULL } },
  { "win.tab-overview", "Files &amp; Tabs", "Tab Overview",       "<Primary><Shift>o", { NULL } },
  { "app.preferences",  "Files &amp; Tabs", "Preferences",        "<Primary>comma",    { NULL } },
  { "app.shortcuts",    "Files &amp; Tabs", "Keyboard Shortcuts", "<Primary>question", { NULL } },
  { "app.quit",         "Files &amp; Tabs", "Quit",               "<Primary>q",        { NULL } },
};

static char *
preferences_file_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "spline", "settings.ini", NULL);
}

static gboolean
accels_equal (const char *a, const char *b)
{
  gboolean a_empty = (!a || !*a);
  gboolean b_empty = (!b || !*b);
  if (a_empty || b_empty)
    return a_empty && b_empty;

  guint ka = 0, kb = 0;
  GdkModifierType ma = 0, mb = 0;
  if (gtk_accelerator_parse (a, &ka, &ma) && gtk_accelerator_parse (b, &kb, &mb))
    return gdk_keyval_to_lower (ka) == gdk_keyval_to_lower (kb) && ma == mb;
  return g_strcmp0 (a, b) == 0;
}

static gboolean
is_global_accel (const char *accel)
{
  if (!accel || !*accel)
    return FALSE;
  guint kv = 0;
  GdkModifierType mods = 0;
  if (!gtk_accelerator_parse (accel, &kv, &mods))
    return FALSE;
  if ((mods & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_META_MASK)) != 0)
    return TRUE;
  return kv >= GDK_KEY_F1 && kv <= GDK_KEY_F35;
}

const SplineKeybindSpec *
spline_preferences_get_keybind_specs (gsize *out_count)
{
  if (out_count)
    *out_count = G_N_ELEMENTS (KEYBIND_SPECS);
  return KEYBIND_SPECS;
}

const SplineKeybindSpec *
spline_preferences_find_keybind_spec (const char *id)
{
  if (!id)
    return NULL;
  for (gsize i = 0; i < G_N_ELEMENTS (KEYBIND_SPECS); i++) {
    if (g_strcmp0 (KEYBIND_SPECS[i].id, id) == 0)
      return &KEYBIND_SPECS[i];
  }
  return NULL;
}

const char *
spline_preferences_get_keybind (const SplinePreferences *prefs, const char *id)
{
  if (prefs && prefs->keybinds && id) {
    const char *ov = g_hash_table_lookup (prefs->keybinds, id);
    if (ov)
      return ov;
  }
  const SplineKeybindSpec *spec = spline_preferences_find_keybind_spec (id);
  return spec ? spec->default_accel : "";
}

gboolean
spline_preferences_is_keybind_custom (const SplinePreferences *prefs, const char *id)
{
  return prefs && prefs->keybinds && id && g_hash_table_contains (prefs->keybinds, id);
}

gboolean
spline_preferences_has_custom_keybinds (const SplinePreferences *prefs)
{
  return prefs && prefs->keybinds && g_hash_table_size (prefs->keybinds) > 0;
}

void
spline_preferences_set_keybind (SplinePreferences *prefs, const char *id, const char *accel)
{
  if (!prefs || !prefs->keybinds || !id)
    return;
  const SplineKeybindSpec *spec = spline_preferences_find_keybind_spec (id);
  if (!spec)
    return;

  const char *val = accel ? accel : "";
  g_autofree char *norm = NULL;
  if (*val) {
    guint kv = 0;
    GdkModifierType mods = 0;
    if (!gtk_accelerator_parse (val, &kv, &mods))
      return;
    norm = gtk_accelerator_name (gdk_keyval_to_lower (kv), mods);
  } else {
    norm = g_strdup ("");
  }

  if (accels_equal (norm, spec->default_accel))
    g_hash_table_remove (prefs->keybinds, id);
  else
    g_hash_table_insert (prefs->keybinds, g_strdup (id), g_steal_pointer (&norm));
}

void
spline_preferences_reset_keybind (SplinePreferences *prefs, const char *id)
{
  if (!prefs || !prefs->keybinds || !id)
    return;
  g_hash_table_remove (prefs->keybinds, id);
}

void
spline_preferences_reset_all_keybinds (SplinePreferences *prefs)
{
  if (!prefs || !prefs->keybinds)
    return;
  g_hash_table_remove_all (prefs->keybinds);
}

const SplineKeybindSpec *
spline_preferences_find_keybind_conflict (const SplinePreferences *prefs,
                                          const char *exclude_id,
                                          const char *accel)
{
  if (!accel || !*accel)
    return NULL;
  for (gsize i = 0; i < G_N_ELEMENTS (KEYBIND_SPECS); i++) {
    const SplineKeybindSpec *spec = &KEYBIND_SPECS[i];
    if (exclude_id && g_strcmp0 (spec->id, exclude_id) == 0)
      continue;
    const char *cur = spline_preferences_get_keybind (prefs, spec->id);
    if (cur && *cur && accels_equal (cur, accel))
      return spec;
  }
  return NULL;
}

char *
spline_preferences_format_accel_label (const char *accel)
{
  if (!accel || !*accel)
    return g_strdup ("Disabled");
  guint kv = 0;
  GdkModifierType mods = 0;
  if (!gtk_accelerator_parse (accel, &kv, &mods))
    return g_strdup ("Disabled");
  return gtk_accelerator_get_label (kv, mods);
}

void
spline_preferences_apply_accelerators (const SplinePreferences *prefs, GtkApplication *app)
{
  if (!app)
    return;
  for (gsize i = 0; i < G_N_ELEMENTS (KEYBIND_SPECS); i++) {
    const SplineKeybindSpec *spec = &KEYBIND_SPECS[i];
    const char *accel = spline_preferences_get_keybind (prefs, spec->id);
    if (accel && *accel && is_global_accel (accel)) {
      const char *accels[5] = { accel, NULL, NULL, NULL, NULL };
      if (!spline_preferences_is_keybind_custom (prefs, spec->id)) {
        for (int j = 0; j < 3 && spec->extra_accels[j]; j++) {
          if (!spline_preferences_find_keybind_conflict (prefs, spec->id, spec->extra_accels[j]))
            accels[1 + j] = spec->extra_accels[j];
        }
      }
      gtk_application_set_accels_for_action (app, spec->id, accels);
    } else {
      const char *none[1] = { NULL };
      gtk_application_set_accels_for_action (app, spec->id, none);
    }
  }
}

const char *
spline_preferences_match_local_keybind (const SplinePreferences *prefs,
                                        guint keyval,
                                        GdkModifierType state)
{
  GdkModifierType mods = state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_SHIFT_MASK);
  if ((mods & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) != 0)
    return NULL;

  for (gsize i = 0; i < G_N_ELEMENTS (KEYBIND_SPECS); i++) {
    const SplineKeybindSpec *spec = &KEYBIND_SPECS[i];
    const char *accel = spline_preferences_get_keybind (prefs, spec->id);
    if (!accel || !*accel || is_global_accel (accel))
      continue;

    guint b_key = 0;
    GdkModifierType b_mods = 0;
    if (!gtk_accelerator_parse (accel, &b_key, &b_mods))
      continue;

    if (gdk_keyval_to_lower (keyval) == gdk_keyval_to_lower (b_key) && mods == b_mods)
      return spec->id;

    if (gdk_keyval_to_lower (b_key) == gdk_keyval_to_upper (b_key) &&
        b_mods == 0 && mods == GDK_SHIFT_MASK && keyval == b_key) {
      return spec->id;
    }
  }
  return NULL;
}

SplinePreferences *
spline_preferences_load (void)
{
  SplinePreferences *prefs = g_new0 (SplinePreferences, 1);
  prefs->color_scheme = SPLINE_COLOR_SCHEME_SYSTEM;
  prefs->default_width = 800;
  prefs->default_height = 600;
  prefs->default_stroke_width = 2.0;
  prefs->default_background = g_strdup ("transparent");
  prefs->show_grid_default = FALSE;
  prefs->snap_to_objects = TRUE;
  prefs->show_toolbar = TRUE;
  prefs->startup_window_mode = SPLINE_WINDOW_SIZE_DEFAULT;
  prefs->fit_canvas_on_startup = TRUE;
  prefs->last_window_width = SPLINE_DEFAULT_WINDOW_WIDTH;
  prefs->last_window_height = SPLINE_DEFAULT_WINDOW_HEIGHT;
  prefs->last_window_maximized = FALSE;
  prefs->keybinds = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);

  g_autofree char *path = preferences_file_path ();
  g_autoptr (GKeyFile) kf = g_key_file_new ();
  if (!g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, NULL))
    return prefs;

  if (g_key_file_has_key (kf, "Appearance", "ColorScheme", NULL))
    prefs->color_scheme = (SplineColorSchemePref) CLAMP (
        g_key_file_get_integer (kf, "Appearance", "ColorScheme", NULL),
        SPLINE_COLOR_SCHEME_SYSTEM, SPLINE_COLOR_SCHEME_DARK);
  if (g_key_file_has_key (kf, "Appearance", "ShowGridDefault", NULL))
    prefs->show_grid_default = g_key_file_get_boolean (kf, "Appearance", "ShowGridDefault", NULL);
  if (g_key_file_has_key (kf, "Appearance", "SnapToObjects", NULL))
    prefs->snap_to_objects = g_key_file_get_boolean (kf, "Appearance", "SnapToObjects", NULL);
  if (g_key_file_has_key (kf, "Appearance", "ShowToolbar", NULL))
    prefs->show_toolbar = g_key_file_get_boolean (kf, "Appearance", "ShowToolbar", NULL);

  if (g_key_file_has_key (kf, "Behavior", "StartupWindowMode", NULL))
    prefs->startup_window_mode = (SplineStartupWindowMode) CLAMP (
        g_key_file_get_integer (kf, "Behavior", "StartupWindowMode", NULL),
        SPLINE_WINDOW_SIZE_REMEMBER, SPLINE_WINDOW_SIZE_DEFAULT);
  if (g_key_file_has_key (kf, "Behavior", "FitCanvasOnStartup", NULL))
    prefs->fit_canvas_on_startup = g_key_file_get_boolean (kf, "Behavior", "FitCanvasOnStartup", NULL);

  if (g_key_file_has_key (kf, "Window", "Width", NULL))
    prefs->last_window_width = CLAMP (g_key_file_get_integer (kf, "Window", "Width", NULL), 480, 8192);
  if (g_key_file_has_key (kf, "Window", "Height", NULL))
    prefs->last_window_height = CLAMP (g_key_file_get_integer (kf, "Window", "Height", NULL), 360, 8192);
  if (g_key_file_has_key (kf, "Window", "Maximized", NULL))
    prefs->last_window_maximized = g_key_file_get_boolean (kf, "Window", "Maximized", NULL);

  if (g_key_file_has_key (kf, "Canvas", "DefaultWidth", NULL))
    prefs->default_width = CLAMP (g_key_file_get_integer (kf, "Canvas", "DefaultWidth", NULL), 16, 8192);
  if (g_key_file_has_key (kf, "Canvas", "DefaultHeight", NULL))
    prefs->default_height = CLAMP (g_key_file_get_integer (kf, "Canvas", "DefaultHeight", NULL), 16, 8192);
  if (g_key_file_has_key (kf, "Canvas", "DefaultStrokeWidth", NULL))
    prefs->default_stroke_width = CLAMP (g_key_file_get_double (kf, "Canvas", "DefaultStrokeWidth", NULL), 0.5, 64.0);
  if (g_key_file_has_key (kf, "Canvas", "DefaultBackground", NULL)) {
    g_autofree char *bg = g_key_file_get_string (kf, "Canvas", "DefaultBackground", NULL);
    if (bg && *bg) {
      g_free (prefs->default_background);
      prefs->default_background = g_steal_pointer (&bg);
    }
  }

  if (g_key_file_has_group (kf, "Shortcuts")) {
    gsize n_keys = 0;
    g_auto (GStrv) keys = g_key_file_get_keys (kf, "Shortcuts", &n_keys, NULL);
    for (gsize i = 0; keys && i < n_keys; i++) {
      if (!spline_preferences_find_keybind_spec (keys[i]))
        continue;
      g_autofree char *val = g_key_file_get_string (kf, "Shortcuts", keys[i], NULL);
      if (val) {
        guint kv = 0;
        GdkModifierType mods = 0;
        if (*val == '\0' || gtk_accelerator_parse (val, &kv, &mods))
          spline_preferences_set_keybind (prefs, keys[i], val);
      }
    }
  }
  return prefs;
}

void
spline_preferences_save (const SplinePreferences *prefs)
{
  if (!prefs) return;
  g_autofree char *path = preferences_file_path ();
  g_autofree char *dir = g_path_get_dirname (path);
  g_mkdir_with_parents (dir, 0755);

  g_autoptr (GKeyFile) kf = g_key_file_new ();
  g_key_file_set_integer (kf, "Appearance", "ColorScheme", (int) prefs->color_scheme);
  g_key_file_set_boolean (kf, "Appearance", "ShowGridDefault", prefs->show_grid_default);
  g_key_file_set_boolean (kf, "Appearance", "SnapToObjects", prefs->snap_to_objects);
  g_key_file_set_boolean (kf, "Appearance", "ShowToolbar", prefs->show_toolbar);
  g_key_file_set_integer (kf, "Behavior", "StartupWindowMode", (int) prefs->startup_window_mode);
  g_key_file_set_boolean (kf, "Behavior", "FitCanvasOnStartup", prefs->fit_canvas_on_startup);
  g_key_file_set_integer (kf, "Window", "Width", prefs->last_window_width);
  g_key_file_set_integer (kf, "Window", "Height", prefs->last_window_height);
  g_key_file_set_boolean (kf, "Window", "Maximized", prefs->last_window_maximized);
  g_key_file_set_integer (kf, "Canvas", "DefaultWidth", prefs->default_width);
  g_key_file_set_integer (kf, "Canvas", "DefaultHeight", prefs->default_height);
  g_key_file_set_double (kf, "Canvas", "DefaultStrokeWidth", prefs->default_stroke_width);
  g_key_file_set_string (kf, "Canvas", "DefaultBackground",
                         prefs->default_background ? prefs->default_background : "transparent");

  if (prefs->keybinds) {
    GHashTableIter it; gpointer k, v;
    g_hash_table_iter_init (&it, prefs->keybinds);
    while (g_hash_table_iter_next (&it, &k, &v))
      g_key_file_set_string (kf, "Shortcuts", (const char *) k, (const char *) v);
  }
  g_key_file_save_to_file (kf, path, NULL);
}

void
spline_preferences_free (SplinePreferences *prefs)
{
  if (!prefs) return;
  g_free (prefs->default_background);
  g_clear_pointer (&prefs->keybinds, g_hash_table_unref);
  g_free (prefs);
}

void
spline_preferences_apply_theme (const SplinePreferences *prefs)
{
  AdwStyleManager *sm = adw_style_manager_get_default ();
  if (!sm || !prefs) return;
  AdwColorScheme scheme = ADW_COLOR_SCHEME_DEFAULT;
  if (prefs->color_scheme == SPLINE_COLOR_SCHEME_LIGHT)
    scheme = ADW_COLOR_SCHEME_FORCE_LIGHT;
  else if (prefs->color_scheme == SPLINE_COLOR_SCHEME_DARK)
    scheme = ADW_COLOR_SCHEME_FORCE_DARK;
  adw_style_manager_set_color_scheme (sm, scheme);
}

/* ============================================================================
 * Theme Selector Widget (Follow / Light / Dark circles)
 * ============================================================================ */

typedef struct {
  SplinePreferences *prefs;
  SplinePreferencesChangedCallback on_changed;
  gpointer user_data;
  GtkToggleButton *btns[3];
  GtkWidget *checks[3];
  gboolean syncing;
} ThemeSelectorCtx;

static void
sync_theme_selector (ThemeSelectorCtx *ctx)
{
  ctx->syncing = TRUE;
  for (int i = 0; i < 3; i++) {
    gboolean active = ((int) ctx->prefs->color_scheme == i);
    gtk_toggle_button_set_active (ctx->btns[i], active);
    gtk_widget_set_visible (ctx->checks[i], active);
  }
  ctx->syncing = FALSE;
}

static void
on_theme_circle_toggled (GtkToggleButton *btn, gpointer user_data)
{
  ThemeSelectorCtx *ctx = user_data;
  if (ctx->syncing || !gtk_toggle_button_get_active (btn))
    return;
  int scheme = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (btn), "spline-scheme"));
  ctx->prefs->color_scheme = (SplineColorSchemePref) CLAMP (scheme, 0, 2);
  spline_preferences_apply_theme (ctx->prefs);
  spline_preferences_save (ctx->prefs);
  sync_theme_selector (ctx);
  if (ctx->on_changed)
    ctx->on_changed (ctx->prefs, ctx->user_data);
}

GtkWidget *
spline_theme_selector_new (SplinePreferences *prefs,
                           SplinePreferencesChangedCallback on_changed,
                           gpointer user_data)
{
  ThemeSelectorCtx *ctx = g_new0 (ThemeSelectorCtx, 1);
  ctx->prefs = prefs;
  ctx->on_changed = on_changed;
  ctx->user_data = user_data;

  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  gtk_widget_set_halign (box, GTK_ALIGN_CENTER);
  gtk_widget_add_css_class (box, "spline-theme-selector");
  g_object_set_data_full (G_OBJECT (box), "theme-ctx", ctx, g_free);

  const char *classes[3] = { "follow", "light", "dark" };
  const char *tips[3] = { "Follow System", "Light", "Dark" };
  GtkToggleButton *anchor = NULL;
  for (int i = 0; i < 3; i++) {
    GtkWidget *ov = gtk_overlay_new ();
    GtkWidget *btn = gtk_toggle_button_new ();
    gtk_widget_add_css_class (btn, "spline-theme-circle");
    gtk_widget_add_css_class (btn, classes[i]);
    gtk_widget_set_tooltip_text (btn, tips[i]);
    if (!anchor) anchor = GTK_TOGGLE_BUTTON (btn);
    else gtk_toggle_button_set_group (GTK_TOGGLE_BUTTON (btn), anchor);
    g_object_set_data (G_OBJECT (btn), "spline-scheme", GINT_TO_POINTER (i));
    g_signal_connect (btn, "toggled", G_CALLBACK (on_theme_circle_toggled), ctx);
    gtk_overlay_set_child (GTK_OVERLAY (ov), btn);

    GtkWidget *chk = gtk_image_new_from_icon_name ("object-select-symbolic");
    gtk_image_set_pixel_size (GTK_IMAGE (chk), 12);
    gtk_widget_add_css_class (chk, "spline-theme-check");
    gtk_widget_set_halign (chk, GTK_ALIGN_END);
    gtk_widget_set_valign (chk, GTK_ALIGN_END);
    gtk_widget_set_can_target (chk, FALSE);
    gtk_overlay_add_overlay (GTK_OVERLAY (ov), chk);

    ctx->btns[i] = GTK_TOGGLE_BUTTON (btn);
    ctx->checks[i] = chk;
    gtk_box_append (GTK_BOX (box), ov);
  }
  sync_theme_selector (ctx);
  return box;
}

/* ============================================================================
 * Preferences Dialog (General + Shortcuts with Interactive Capture)
 * ============================================================================ */

typedef struct {
  const SplineKeybindSpec *spec;
  GtkWidget *accel_label;
  GtkWidget *reset_btn;
} ShortcutRowRef;

typedef struct {
  SplinePreferences *prefs;
  SplinePreferencesChangedCallback on_changed;
  gpointer user_data;
  AdwDialog *prefs_dialog;
  GPtrArray *rows; /* ShortcutRowRef* */
  GtkWidget *reset_all_btn;

  AdwDialog *capture_dialog;
  const SplineKeybindSpec *capture_spec;
  GtkWidget *capture_preview_label;
  GtkWidget *capture_conflict_label;
  GtkWidget *capture_set_btn;
  char *pending_accel;
  const SplineKeybindSpec *pending_conflict;
  gboolean has_pending;
} PrefsDialogCtx;

static void
prefs_dialog_ctx_free (gpointer p)
{
  PrefsDialogCtx *ctx = p;
  if (!ctx) return;
  g_clear_pointer (&ctx->rows, g_ptr_array_unref);
  g_free (ctx->pending_accel);
  g_free (ctx);
}

static void
notify_changed (PrefsDialogCtx *ctx)
{
  spline_preferences_save (ctx->prefs);
  spline_preferences_apply_theme (ctx->prefs);
  if (ctx->on_changed)
    ctx->on_changed (ctx->prefs, ctx->user_data);
}

static void
refresh_shortcut_rows (PrefsDialogCtx *ctx)
{
  if (!ctx || !ctx->rows) return;
  for (guint i = 0; i < ctx->rows->len; i++) {
    ShortcutRowRef *ref = g_ptr_array_index (ctx->rows, i);
    const char *accel = spline_preferences_get_keybind (ctx->prefs, ref->spec->id);
    gboolean disabled = (!accel || !*accel);
    g_autofree char *lbl = spline_preferences_format_accel_label (accel);
    gtk_label_set_text (GTK_LABEL (ref->accel_label), lbl);
    if (disabled) {
      gtk_widget_remove_css_class (ref->accel_label, "spline-keycap-label");
      gtk_widget_add_css_class (ref->accel_label, "dim-label");
    } else {
      gtk_widget_remove_css_class (ref->accel_label, "dim-label");
      gtk_widget_add_css_class (ref->accel_label, "spline-keycap-label");
    }
    gtk_widget_set_visible (ref->reset_btn,
                            spline_preferences_is_keybind_custom (ctx->prefs, ref->spec->id));
  }
  if (ctx->reset_all_btn)
    gtk_widget_set_sensitive (ctx->reset_all_btn,
                              spline_preferences_has_custom_keybinds (ctx->prefs));
}

static void
on_shortcut_reset_one_clicked (GtkButton *btn, gpointer user_data)
{
  PrefsDialogCtx *ctx = user_data;
  const char *id = g_object_get_data (G_OBJECT (btn), "spline-keybind-id");
  spline_preferences_reset_keybind (ctx->prefs, id);
  notify_changed (ctx);
  refresh_shortcut_rows (ctx);
}

static void
on_shortcuts_reset_all_clicked (GtkButton *btn G_GNUC_UNUSED, gpointer user_data)
{
  PrefsDialogCtx *ctx = user_data;
  spline_preferences_reset_all_keybinds (ctx->prefs);
  notify_changed (ctx);
  refresh_shortcut_rows (ctx);
}

static void
close_capture_dialog (PrefsDialogCtx *ctx)
{
  AdwDialog *dlg = ctx->capture_dialog;
  ctx->capture_dialog = NULL;
  if (dlg) adw_dialog_close (dlg);
}

static void
on_capture_dialog_closed (AdwDialog *dlg G_GNUC_UNUSED, gpointer user_data)
{
  PrefsDialogCtx *ctx = user_data;
  ctx->capture_dialog = NULL;
  ctx->capture_spec = NULL;
  g_clear_pointer (&ctx->pending_accel, g_free);
  ctx->pending_conflict = NULL;
  ctx->has_pending = FALSE;
}

static void
update_capture_preview (PrefsDialogCtx *ctx, const char *accel)
{
  g_free (ctx->pending_accel);
  ctx->pending_accel = g_strdup (accel ? accel : "");
  ctx->has_pending = TRUE;

  g_autofree char *lbl = spline_preferences_format_accel_label (ctx->pending_accel);
  gtk_widget_remove_css_class (ctx->capture_preview_label, "dim-label");
  gtk_label_set_text (GTK_LABEL (ctx->capture_preview_label), lbl);

  ctx->pending_conflict =
      (*ctx->pending_accel)
        ? spline_preferences_find_keybind_conflict (ctx->prefs, ctx->capture_spec->id, ctx->pending_accel)
        : NULL;
  if (ctx->pending_conflict) {
    g_autofree char *warn = g_strdup_printf ("Already used by “%s” — setting will reassign it",
                                             ctx->pending_conflict->label);
    gtk_label_set_text (GTK_LABEL (ctx->capture_conflict_label), warn);
    gtk_widget_set_visible (ctx->capture_conflict_label, TRUE);
  } else {
    gtk_widget_set_visible (ctx->capture_conflict_label, FALSE);
  }
  gtk_widget_set_sensitive (ctx->capture_set_btn, TRUE);
}

static void
on_capture_set_clicked (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  PrefsDialogCtx *ctx = user_data;
  if (!ctx->has_pending || !ctx->capture_spec) return;
  if (ctx->pending_accel && *ctx->pending_accel && ctx->pending_conflict)
    spline_preferences_set_keybind (ctx->prefs, ctx->pending_conflict->id, "");
  spline_preferences_set_keybind (ctx->prefs, ctx->capture_spec->id, ctx->pending_accel);
  close_capture_dialog (ctx);
  notify_changed (ctx);
  refresh_shortcut_rows (ctx);
}

static void
on_capture_clear_clicked (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  PrefsDialogCtx *ctx = user_data;
  if (!ctx->capture_spec) return;
  spline_preferences_set_keybind (ctx->prefs, ctx->capture_spec->id, "");
  close_capture_dialog (ctx);
  notify_changed (ctx);
  refresh_shortcut_rows (ctx);
}

static void
on_capture_reset_clicked (GtkButton *b G_GNUC_UNUSED, gpointer user_data)
{
  PrefsDialogCtx *ctx = user_data;
  if (!ctx->capture_spec) return;
  spline_preferences_reset_keybind (ctx->prefs, ctx->capture_spec->id);
  close_capture_dialog (ctx);
  notify_changed (ctx);
  refresh_shortcut_rows (ctx);
}

static gboolean
on_capture_key_pressed (GtkEventControllerKey *ctrl,
                        guint keyval,
                        guint keycode G_GNUC_UNUSED,
                        GdkModifierType state,
                        gpointer user_data)
{
  PrefsDialogCtx *ctx = user_data;
  GdkEvent *ev = gtk_event_controller_get_current_event (GTK_EVENT_CONTROLLER (ctrl));
  if (ev && gdk_key_event_is_modifier (ev))
    return FALSE;

  GdkModifierType mods = state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_SHIFT_MASK);
  if (mods == 0) {
    if (keyval == GDK_KEY_Escape) { close_capture_dialog (ctx); return TRUE; }
    if (keyval == GDK_KEY_BackSpace) { update_capture_preview (ctx, ""); return TRUE; }
    if (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) {
      if (ctx->has_pending) on_capture_set_clicked (NULL, ctx);
      return TRUE;
    }
    if (keyval == GDK_KEY_space) return TRUE;
  }

  guint lower = gdk_keyval_to_lower (keyval);
  guint upper = gdk_keyval_to_upper (keyval);
  gboolean is_letter = (lower != upper);
  guint norm_key = is_letter ? lower : keyval;
  if (!is_letter && mods == GDK_SHIFT_MASK)
    mods = 0;

  g_autofree char *accel = gtk_accelerator_name (norm_key, mods);
  if (accel && *accel)
    update_capture_preview (ctx, accel);
  return TRUE;
}

static void
open_shortcut_capture_dialog (PrefsDialogCtx *ctx, const SplineKeybindSpec *spec)
{
  if (ctx->capture_dialog || !spec) return;
  ctx->capture_spec = spec;
  ctx->has_pending = FALSE;
  ctx->pending_conflict = NULL;
  g_clear_pointer (&ctx->pending_accel, g_free);

  AdwDialog *dlg = adw_dialog_new ();
  adw_dialog_set_title (dlg, "Set Shortcut");
  adw_dialog_set_content_width (dlg, 360);
  ctx->capture_dialog = dlg;

  GtkWidget *toolbar = adw_toolbar_view_new ();
  GtkWidget *header = adw_header_bar_new ();
  adw_header_bar_set_show_start_title_buttons (ADW_HEADER_BAR (header), FALSE);
  adw_header_bar_set_show_end_title_buttons (ADW_HEADER_BAR (header), FALSE);

  GtkWidget *cancel_btn = gtk_button_new_with_label ("Cancel");
  g_signal_connect_swapped (cancel_btn, "clicked", G_CALLBACK (close_capture_dialog), ctx);
  adw_header_bar_pack_start (ADW_HEADER_BAR (header), cancel_btn);

  ctx->capture_set_btn = gtk_button_new_with_label ("Set");
  gtk_widget_add_css_class (ctx->capture_set_btn, "suggested-action");
  gtk_widget_set_sensitive (ctx->capture_set_btn, FALSE);
  g_signal_connect (ctx->capture_set_btn, "clicked", G_CALLBACK (on_capture_set_clicked), ctx);
  adw_header_bar_pack_end (ADW_HEADER_BAR (header), ctx->capture_set_btn);
  adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (toolbar), header);

  GtkWidget *content = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
  gtk_widget_set_margin_top (content, 18);
  gtk_widget_set_margin_bottom (content, 18);
  gtk_widget_set_margin_start (content, 18);
  gtk_widget_set_margin_end (content, 18);

  g_autofree char *prompt = g_strdup_printf ("Press a new shortcut for “%s”", spec->label);
  GtkWidget *prompt_lbl = gtk_label_new (prompt);
  gtk_label_set_wrap (GTK_LABEL (prompt_lbl), TRUE);
  gtk_label_set_justify (GTK_LABEL (prompt_lbl), GTK_JUSTIFY_CENTER);
  gtk_box_append (GTK_BOX (content), prompt_lbl);

  ctx->capture_preview_label = gtk_label_new ("Press keys…");
  gtk_widget_add_css_class (ctx->capture_preview_label, "spline-keycap-preview");
  gtk_widget_add_css_class (ctx->capture_preview_label, "dim-label");
  gtk_widget_set_halign (ctx->capture_preview_label, GTK_ALIGN_CENTER);
  gtk_box_append (GTK_BOX (content), ctx->capture_preview_label);

  ctx->capture_conflict_label = gtk_label_new ("");
  gtk_widget_add_css_class (ctx->capture_conflict_label, "warning");
  gtk_widget_add_css_class (ctx->capture_conflict_label, "caption");
  gtk_label_set_wrap (GTK_LABEL (ctx->capture_conflict_label), TRUE);
  gtk_label_set_justify (GTK_LABEL (ctx->capture_conflict_label), GTK_JUSTIFY_CENTER);
  gtk_widget_set_visible (ctx->capture_conflict_label, FALSE);
  gtk_box_append (GTK_BOX (content), ctx->capture_conflict_label);

  GtkWidget *hint_lbl = gtk_label_new ("Backspace to disable · Escape to cancel");
  gtk_widget_add_css_class (hint_lbl, "spline-dim-label");
  gtk_widget_add_css_class (hint_lbl, "caption");
  gtk_widget_set_halign (hint_lbl, GTK_ALIGN_CENTER);
  gtk_box_append (GTK_BOX (content), hint_lbl);

  GtkWidget *btn_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_set_halign (btn_row, GTK_ALIGN_CENTER);
  gtk_widget_set_margin_top (btn_row, 4);
  GtkWidget *clear_btn = gtk_button_new_with_label ("Clear");
  g_signal_connect (clear_btn, "clicked", G_CALLBACK (on_capture_clear_clicked), ctx);
  gtk_box_append (GTK_BOX (btn_row), clear_btn);
  GtkWidget *reset_btn = gtk_button_new_with_label ("Reset Default");
  g_signal_connect (reset_btn, "clicked", G_CALLBACK (on_capture_reset_clicked), ctx);
  gtk_box_append (GTK_BOX (btn_row), reset_btn);
  gtk_box_append (GTK_BOX (content), btn_row);

  GtkEventController *key_ctrl = gtk_event_controller_key_new ();
  gtk_event_controller_set_propagation_phase (key_ctrl, GTK_PHASE_CAPTURE);
  g_signal_connect (key_ctrl, "key-pressed", G_CALLBACK (on_capture_key_pressed), ctx);
  gtk_widget_add_controller (GTK_WIDGET (dlg), key_ctrl);
  g_signal_connect (dlg, "closed", G_CALLBACK (on_capture_dialog_closed), ctx);

  adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (toolbar), content);
  adw_dialog_set_child (dlg, toolbar);
  adw_dialog_present (dlg, GTK_WIDGET (ctx->prefs_dialog));
}

static void
on_shortcut_row_activated (AdwActionRow *row, gpointer user_data)
{
  PrefsDialogCtx *ctx = user_data;
  const SplineKeybindSpec *spec = g_object_get_data (G_OBJECT (row), "spline-keybind-spec");
  open_shortcut_capture_dialog (ctx, spec);
}

static GtkWidget *
build_shortcuts_page (PrefsDialogCtx *ctx)
{
  GtkWidget *page = adw_preferences_page_new ();
  adw_preferences_page_set_name (ADW_PREFERENCES_PAGE (page), "shortcuts");
  adw_preferences_page_set_title (ADW_PREFERENCES_PAGE (page), "Shortcuts");
  adw_preferences_page_set_icon_name (ADW_PREFERENCES_PAGE (page), "input-keyboard-symbolic");

  gsize n_specs = 0;
  const SplineKeybindSpec *specs = spline_preferences_get_keybind_specs (&n_specs);
  GtkWidget *cur_grp = NULL;
  const char *cur_sec = NULL;

  for (gsize i = 0; i < n_specs; i++) {
    const SplineKeybindSpec *spec = &specs[i];
    if (!cur_grp || g_strcmp0 (cur_sec, spec->section) != 0) {
      cur_sec = spec->section;
      cur_grp = adw_preferences_group_new ();
      adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (cur_grp), cur_sec);
      if (i == 0) {
        ctx->reset_all_btn = gtk_button_new_with_label ("Reset All");
        gtk_widget_add_css_class (ctx->reset_all_btn, "flat");
        g_signal_connect (ctx->reset_all_btn, "clicked",
                          G_CALLBACK (on_shortcuts_reset_all_clicked), ctx);
        adw_preferences_group_set_header_suffix (ADW_PREFERENCES_GROUP (cur_grp), ctx->reset_all_btn);
      }
      adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (cur_grp));
    }

    GtkWidget *row = adw_action_row_new ();
    adw_preferences_row_set_title (ADW_PREFERENCES_ROW (row), spec->label);
    gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (row), TRUE);
    g_object_set_data (G_OBJECT (row), "spline-keybind-spec", (gpointer) spec);
    g_signal_connect (row, "activated", G_CALLBACK (on_shortcut_row_activated), ctx);

    GtkWidget *accel_lbl = gtk_label_new ("");
    gtk_widget_set_valign (accel_lbl, GTK_ALIGN_CENTER);
    adw_action_row_add_suffix (ADW_ACTION_ROW (row), accel_lbl);

    GtkWidget *reset_btn = gtk_button_new_from_icon_name ("edit-undo-symbolic");
    gtk_widget_add_css_class (reset_btn, "flat");
    gtk_widget_set_valign (reset_btn, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text (reset_btn, "Reset to Default");
    g_object_set_data (G_OBJECT (reset_btn), "spline-keybind-id", (gpointer) spec->id);
    g_signal_connect (reset_btn, "clicked", G_CALLBACK (on_shortcut_reset_one_clicked), ctx);
    adw_action_row_add_suffix (ADW_ACTION_ROW (row), reset_btn);

    adw_preferences_group_add (ADW_PREFERENCES_GROUP (cur_grp), row);

    ShortcutRowRef *ref = g_new0 (ShortcutRowRef, 1);
    ref->spec = spec;
    ref->accel_label = accel_lbl;
    ref->reset_btn = reset_btn;
    g_ptr_array_add (ctx->rows, ref);
  }

  refresh_shortcut_rows (ctx);
  return page;
}

static void on_grid_def_toggled (GObject *o, GParamSpec *p G_GNUC_UNUSED, gpointer d)
{ PrefsDialogCtx *c = d; c->prefs->show_grid_default = adw_switch_row_get_active (ADW_SWITCH_ROW (o)); notify_changed (c); }
static void on_snap_obj_toggled (GObject *o, GParamSpec *p G_GNUC_UNUSED, gpointer d)
{ PrefsDialogCtx *c = d; c->prefs->snap_to_objects = adw_switch_row_get_active (ADW_SWITCH_ROW (o)); notify_changed (c); }
static void on_toolbar_toggled (GObject *o, GParamSpec *p G_GNUC_UNUSED, gpointer d)
{ PrefsDialogCtx *c = d; c->prefs->show_toolbar = adw_switch_row_get_active (ADW_SWITCH_ROW (o)); notify_changed (c); }
static void on_win_mode_changed (GObject *o, GParamSpec *p G_GNUC_UNUSED, gpointer d)
{ PrefsDialogCtx *c = d; c->prefs->startup_window_mode = (SplineStartupWindowMode) CLAMP ((int) adw_combo_row_get_selected (ADW_COMBO_ROW (o)), 0, 2); notify_changed (c); }
static void on_fit_startup_toggled (GObject *o, GParamSpec *p G_GNUC_UNUSED, gpointer d)
{ PrefsDialogCtx *c = d; c->prefs->fit_canvas_on_startup = adw_switch_row_get_active (ADW_SWITCH_ROW (o)); notify_changed (c); }
static void on_def_w_changed (GObject *o, GParamSpec *p G_GNUC_UNUSED, gpointer d)
{ PrefsDialogCtx *c = d; c->prefs->default_width = (int) lround (adw_spin_row_get_value (ADW_SPIN_ROW (o))); notify_changed (c); }
static void on_def_h_changed (GObject *o, GParamSpec *p G_GNUC_UNUSED, gpointer d)
{ PrefsDialogCtx *c = d; c->prefs->default_height = (int) lround (adw_spin_row_get_value (ADW_SPIN_ROW (o))); notify_changed (c); }
static void on_def_sw_changed (GObject *o, GParamSpec *p G_GNUC_UNUSED, gpointer d)
{ PrefsDialogCtx *c = d; c->prefs->default_stroke_width = adw_spin_row_get_value (ADW_SPIN_ROW (o)); notify_changed (c); }
static void on_def_bg_changed (GObject *o, GParamSpec *p G_GNUC_UNUSED, gpointer d)
{
  PrefsDialogCtx *c = d;
  static const char *bgs[3] = { "transparent", "#ffffff", "#241f31" };
  guint i = MIN (adw_combo_row_get_selected (ADW_COMBO_ROW (o)), 2u);
  g_free (c->prefs->default_background);
  c->prefs->default_background = g_strdup (bgs[i]);
  notify_changed (c);
}

void
spline_preferences_dialog_present (SplinePreferences *prefs,
                                   GtkWidget *parent,
                                   const char *initial_page,
                                   SplinePreferencesChangedCallback on_changed,
                                   gpointer user_data)
{
  AdwDialog *dlg = adw_preferences_dialog_new ();
  adw_dialog_set_title (dlg, "Preferences");
  adw_preferences_dialog_set_search_enabled (ADW_PREFERENCES_DIALOG (dlg), TRUE);

  PrefsDialogCtx *ctx = g_new0 (PrefsDialogCtx, 1);
  ctx->prefs = prefs;
  ctx->on_changed = on_changed;
  ctx->user_data = user_data;
  ctx->prefs_dialog = dlg;
  ctx->rows = g_ptr_array_new_with_free_func (g_free);
  g_object_set_data_full (G_OBJECT (dlg), "prefs-ctx", ctx, prefs_dialog_ctx_free);

  GtkWidget *page = adw_preferences_page_new ();
  adw_preferences_page_set_name (ADW_PREFERENCES_PAGE (page), "general");
  adw_preferences_page_set_title (ADW_PREFERENCES_PAGE (page), "General");
  adw_preferences_page_set_icon_name (ADW_PREFERENCES_PAGE (page), "applications-graphics-symbolic");

  /* Appearance */
  GtkWidget *app_grp = adw_preferences_group_new ();
  adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (app_grp), "Appearance");

  GtkWidget *grid_row = adw_switch_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (grid_row), "Show Grid by Default");
  adw_action_row_set_subtitle (ADW_ACTION_ROW (grid_row), "Display artboard alignment grid on new canvases");
  adw_switch_row_set_active (ADW_SWITCH_ROW (grid_row), prefs->show_grid_default);
  g_signal_connect (grid_row, "notify::active", G_CALLBACK (on_grid_def_toggled), ctx);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (app_grp), grid_row);

  GtkWidget *snap_row = adw_switch_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (snap_row), "Smart Alignment Guides");
  adw_action_row_set_subtitle (ADW_ACTION_ROW (snap_row), "Snap objects to nearby edges and artboard centers");
  adw_switch_row_set_active (ADW_SWITCH_ROW (snap_row), prefs->snap_to_objects);
  g_signal_connect (snap_row, "notify::active", G_CALLBACK (on_snap_obj_toggled), ctx);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (app_grp), snap_row);

  GtkWidget *tb_row = adw_switch_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (tb_row), "Floating Toolbar");
  adw_action_row_set_subtitle (ADW_ACTION_ROW (tb_row), "Show bottom floating tool controls on the canvas");
  adw_switch_row_set_active (ADW_SWITCH_ROW (tb_row), prefs->show_toolbar);
  g_signal_connect (tb_row, "notify::active", G_CALLBACK (on_toolbar_toggled), ctx);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (app_grp), tb_row);
  adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (app_grp));

  /* Behavior */
  GtkWidget *beh_grp = adw_preferences_group_new ();
  adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (beh_grp), "Behavior");

  const char *const win_modes[] = { "Remember Previous Size", "Fit Window to Canvas", "Default Size", NULL };
  GtkWidget *wm_row = adw_combo_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (wm_row), "Startup Window Size");
  adw_action_row_set_subtitle (ADW_ACTION_ROW (wm_row), "Choose how the window is sized when Spline opens");
  adw_combo_row_set_model (ADW_COMBO_ROW (wm_row), G_LIST_MODEL (gtk_string_list_new (win_modes)));
  adw_combo_row_set_selected (ADW_COMBO_ROW (wm_row), (guint) prefs->startup_window_mode);
  g_signal_connect (wm_row, "notify::selected", G_CALLBACK (on_win_mode_changed), ctx);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (beh_grp), wm_row);

  GtkWidget *fit_row = adw_switch_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (fit_row), "Fit Canvas to Window on Startup");
  adw_action_row_set_subtitle (ADW_ACTION_ROW (fit_row), "Automatically zoom the canvas to fit the window when opened");
  adw_switch_row_set_active (ADW_SWITCH_ROW (fit_row), prefs->fit_canvas_on_startup);
  g_signal_connect (fit_row, "notify::active", G_CALLBACK (on_fit_startup_toggled), ctx);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (beh_grp), fit_row);
  adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (beh_grp));

  /* New Canvas Defaults */
  GtkWidget *can_grp = adw_preferences_group_new ();
  adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (can_grp), "New Canvas Defaults");

  GtkWidget *w_row = adw_spin_row_new_with_range (16.0, 8192.0, 16.0);
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (w_row), "Default Width (px)");
  adw_spin_row_set_value (ADW_SPIN_ROW (w_row), (double) prefs->default_width);
  g_signal_connect (w_row, "notify::value", G_CALLBACK (on_def_w_changed), ctx);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (can_grp), w_row);

  GtkWidget *h_row = adw_spin_row_new_with_range (16.0, 8192.0, 16.0);
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (h_row), "Default Height (px)");
  adw_spin_row_set_value (ADW_SPIN_ROW (h_row), (double) prefs->default_height);
  g_signal_connect (h_row, "notify::value", G_CALLBACK (on_def_h_changed), ctx);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (can_grp), h_row);

  GtkWidget *sw_row = adw_spin_row_new_with_range (0.5, 64.0, 0.5);
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (sw_row), "Default Stroke Width (px)");
  adw_spin_row_set_digits (ADW_SPIN_ROW (sw_row), 1);
  adw_spin_row_set_value (ADW_SPIN_ROW (sw_row), prefs->default_stroke_width);
  g_signal_connect (sw_row, "notify::value", G_CALLBACK (on_def_sw_changed), ctx);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (can_grp), sw_row);

  const char *const bgs[] = { "Transparent", "White", "Dark", NULL };
  GtkWidget *bg_row = adw_combo_row_new ();
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (bg_row), "Default Background");
  adw_combo_row_set_model (ADW_COMBO_ROW (bg_row), G_LIST_MODEL (gtk_string_list_new (bgs)));
  guint bgi = g_ascii_strcasecmp (prefs->default_background, "#ffffff") == 0 ? 1 :
              g_ascii_strcasecmp (prefs->default_background, "#241f31") == 0 ? 2 : 0;
  adw_combo_row_set_selected (ADW_COMBO_ROW (bg_row), bgi);
  g_signal_connect (bg_row, "notify::selected", G_CALLBACK (on_def_bg_changed), ctx);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (can_grp), bg_row);
  adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (can_grp));

  adw_preferences_dialog_add (ADW_PREFERENCES_DIALOG (dlg), ADW_PREFERENCES_PAGE (page));
  adw_preferences_dialog_add (ADW_PREFERENCES_DIALOG (dlg),
                              ADW_PREFERENCES_PAGE (build_shortcuts_page (ctx)));
  if (initial_page && *initial_page)
    adw_preferences_dialog_set_visible_page_name (ADW_PREFERENCES_DIALOG (dlg), initial_page);
  adw_dialog_present (dlg, parent);
}
