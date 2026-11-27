#include "spline-application.h"

#include "spline-window.h"

struct _SplineApplication {
  AdwApplication parent_instance;
  SplinePreferences *preferences;
};

G_DEFINE_FINAL_TYPE (SplineApplication, spline_application, ADW_TYPE_APPLICATION)

SplinePreferences *
spline_application_get_preferences (SplineApplication *self)
{
  return self->preferences;
}

static void
on_preferences_changed (const SplinePreferences *prefs, gpointer user_data)
{
  SplineApplication *self = SPLINE_APPLICATION (user_data);
  spline_preferences_apply_theme (prefs);
  spline_preferences_apply_accelerators (prefs, GTK_APPLICATION (self));
  spline_preferences_save (prefs);
  for (GList *l = gtk_application_get_windows (GTK_APPLICATION (self)); l; l = l->next) {
    if (SPLINE_IS_WINDOW (l->data))
      spline_window_apply_preferences (SPLINE_WINDOW (l->data));
  }
}

static void
act_preferences (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer user_data)
{
  SplineApplication *self = SPLINE_APPLICATION (user_data);
  GtkWindow *parent = gtk_application_get_active_window (GTK_APPLICATION (self));
  spline_preferences_dialog_present (self->preferences, GTK_WIDGET (parent), "general",
                                     on_preferences_changed, self);
}

static void
act_shortcuts (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer user_data)
{
  SplineApplication *self = SPLINE_APPLICATION (user_data);
  GtkWindow *parent = gtk_application_get_active_window (GTK_APPLICATION (self));
  spline_preferences_dialog_present (self->preferences, GTK_WIDGET (parent), "shortcuts",
                                     on_preferences_changed, self);
}

static void
act_new_window (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer user_data)
{
  SplineWindow *win = spline_window_new (ADW_APPLICATION (user_data));
  spline_window_apply_startup_sizing (win);
  gtk_window_present (GTK_WINDOW (win));
}

static void
act_about (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer user_data)
{
  GtkApplication *app = GTK_APPLICATION (user_data);
  AdwDialog *about = adw_about_dialog_new ();
  adw_about_dialog_set_application_name (ADW_ABOUT_DIALOG (about), SPLINE_APP_NAME);
  adw_about_dialog_set_application_icon (ADW_ABOUT_DIALOG (about), SPLINE_APP_ID);
  adw_about_dialog_set_version (ADW_ABOUT_DIALOG (about), SPLINE_APP_VERSION);
  adw_about_dialog_set_developer_name (ADW_ABOUT_DIALOG (about), "Spline Contributors");
  adw_about_dialog_set_comments (
      ADW_ABOUT_DIALOG (about),
      "A fast, clean GNOME SVG vector graphics editor built with C, GTK 4, and Libadwaita.");
  adw_about_dialog_set_license_type (ADW_ABOUT_DIALOG (about), GTK_LICENSE_MIT_X11);
  adw_dialog_present (about, GTK_WIDGET (gtk_application_get_active_window (app)));
}

static void
act_quit (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer user_data)
{
  GtkApplication *app = GTK_APPLICATION (user_data);
  GtkWindow *active = gtk_application_get_active_window (app);
  if (SPLINE_IS_WINDOW (active))
    spline_window_save_window_state (SPLINE_WINDOW (active));
  g_application_quit (G_APPLICATION (user_data));
}

static void
spline_application_startup (GApplication *app)
{
  SplineApplication *self = SPLINE_APPLICATION (app);
  G_APPLICATION_CLASS (spline_application_parent_class)->startup (app);

  self->preferences = spline_preferences_load ();
  spline_preferences_apply_theme (self->preferences);

  GdkDisplay *display = gdk_display_get_default ();
  if (display) {
    GtkIconTheme *icon_theme = gtk_icon_theme_get_for_display (display);
    gtk_icon_theme_add_resource_path (icon_theme, "/io/github/spondle/Spline/icons");
    gtk_window_set_default_icon_name (SPLINE_APP_ID);

    g_autoptr (GtkCssProvider) provider = gtk_css_provider_new ();
    gtk_css_provider_load_from_resource (provider, "/io/github/spondle/Spline/style.css");
    gtk_style_context_add_provider_for_display (display,
                                                GTK_STYLE_PROVIDER (provider),
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  }

  static const GActionEntry app_actions[] = {
    { "new-window", act_new_window, NULL, NULL, NULL, { 0 } },
    { "preferences", act_preferences, NULL, NULL, NULL, { 0 } },
    { "shortcuts", act_shortcuts, NULL, NULL, NULL, { 0 } },
    { "about", act_about, NULL, NULL, NULL, { 0 } },
    { "quit", act_quit, NULL, NULL, NULL, { 0 } },
  };
  g_action_map_add_action_entries (G_ACTION_MAP (app), app_actions, G_N_ELEMENTS (app_actions), app);

  spline_preferences_apply_accelerators (self->preferences, GTK_APPLICATION (app));
}

static void
spline_application_activate (GApplication *app)
{
  GtkWindow *win = gtk_application_get_active_window (GTK_APPLICATION (app));
  if (!win) {
    SplineWindow *sw = spline_window_new (ADW_APPLICATION (app));
    spline_window_apply_startup_sizing (sw);
    win = GTK_WINDOW (sw);
  }
  gtk_window_present (win);
}

static void
spline_application_open (GApplication *app,
                         GFile **files,
                         gint n_files,
                         const gchar *hint G_GNUC_UNUSED)
{
  GtkWindow *win = gtk_application_get_active_window (GTK_APPLICATION (app));
  gboolean newly_created = FALSE;
  if (!win) {
    win = GTK_WINDOW (spline_window_new_empty (ADW_APPLICATION (app)));
    newly_created = TRUE;
  }

  for (gint i = 0; i < n_files; i++)
    spline_window_open_file (SPLINE_WINDOW (win), files[i]);

  if (adw_tab_view_get_n_pages (spline_window_get_tab_view (SPLINE_WINDOW (win))) == 0)
    spline_window_add_new_tab (SPLINE_WINDOW (win), NULL);

  if (newly_created)
    spline_window_apply_startup_sizing (SPLINE_WINDOW (win));
  gtk_window_present (win);
}

static void
spline_application_finalize (GObject *object)
{
  SplineApplication *self = SPLINE_APPLICATION (object);
  g_clear_pointer (&self->preferences, spline_preferences_free);
  G_OBJECT_CLASS (spline_application_parent_class)->finalize (object);
}

static void
spline_application_class_init (SplineApplicationClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = spline_application_finalize;
  GApplicationClass *ac = G_APPLICATION_CLASS (klass);
  ac->startup = spline_application_startup;
  ac->activate = spline_application_activate;
  ac->open = spline_application_open;
}

static void
spline_application_init (SplineApplication *self G_GNUC_UNUSED)
{
}

SplineApplication *
spline_application_new (void)
{
  return g_object_new (SPLINE_TYPE_APPLICATION,
                       "application-id", SPLINE_APP_ID,
                       "flags", G_APPLICATION_HANDLES_OPEN,
                       NULL);
}
