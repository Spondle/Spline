#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

#define SPLINE_DEFAULT_WINDOW_WIDTH  780
#define SPLINE_DEFAULT_WINDOW_HEIGHT 560

typedef enum {
  SPLINE_COLOR_SCHEME_SYSTEM = 0,
  SPLINE_COLOR_SCHEME_LIGHT  = 1,
  SPLINE_COLOR_SCHEME_DARK   = 2,
} SplineColorSchemePref;

typedef enum {
  SPLINE_WINDOW_SIZE_REMEMBER   = 0,
  SPLINE_WINDOW_SIZE_FIT_CANVAS = 1,
  SPLINE_WINDOW_SIZE_DEFAULT    = 2,
} SplineStartupWindowMode;

typedef struct {
  const char *id;
  const char *section;
  const char *label;
  const char *default_accel;
  const char *extra_accels[3];
} SplineKeybindSpec;

typedef struct {
  SplineColorSchemePref color_scheme;
  int default_width;
  int default_height;
  double default_stroke_width;
  char *default_background;
  gboolean show_grid_default;
  gboolean snap_to_objects;
  gboolean show_toolbar;
  SplineStartupWindowMode startup_window_mode;
  gboolean fit_canvas_on_startup;
  int last_window_width;
  int last_window_height;
  gboolean last_window_maximized;
  GHashTable *keybinds; /* char* action_id -> char* accel ("" = disabled) */
} SplinePreferences;

SplinePreferences *spline_preferences_load (void);
void               spline_preferences_save (const SplinePreferences *prefs);
void               spline_preferences_free (SplinePreferences *prefs);
void               spline_preferences_apply_theme (const SplinePreferences *prefs);

const SplineKeybindSpec *spline_preferences_get_keybind_specs (gsize *out_count);
const SplineKeybindSpec *spline_preferences_find_keybind_spec (const char *id);
const char *             spline_preferences_get_keybind (const SplinePreferences *prefs, const char *id);
gboolean                 spline_preferences_is_keybind_custom (const SplinePreferences *prefs, const char *id);
gboolean                 spline_preferences_has_custom_keybinds (const SplinePreferences *prefs);
void                     spline_preferences_set_keybind (SplinePreferences *prefs, const char *id, const char *accel);
void                     spline_preferences_reset_keybind (SplinePreferences *prefs, const char *id);
void                     spline_preferences_reset_all_keybinds (SplinePreferences *prefs);
const SplineKeybindSpec *spline_preferences_find_keybind_conflict (const SplinePreferences *prefs,
                                                                   const char *exclude_id,
                                                                   const char *accel);
char *                   spline_preferences_format_accel_label (const char *accel);
void                     spline_preferences_apply_accelerators (const SplinePreferences *prefs, GtkApplication *app);
const char *             spline_preferences_match_local_keybind (const SplinePreferences *prefs,
                                                                 guint keyval,
                                                                 GdkModifierType state);

typedef void (*SplinePreferencesChangedCallback) (const SplinePreferences *prefs,
                                                  gpointer user_data);

GtkWidget *spline_theme_selector_new (SplinePreferences *prefs,
                                      SplinePreferencesChangedCallback on_changed,
                                      gpointer user_data);

void spline_preferences_dialog_present (SplinePreferences *prefs,
                                        GtkWidget *parent,
                                        const char *initial_page,
                                        SplinePreferencesChangedCallback on_changed,
                                        gpointer user_data);

G_END_DECLS
