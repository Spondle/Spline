#include "spline-application.h"

#include "spline-window.h"

struct _SplineApplication {
  AdwApplication parent_instance;
};

G_DEFINE_FINAL_TYPE (SplineApplication, spline_application, ADW_TYPE_APPLICATION)

static void
act_new_window (GSimpleAction *a G_GNUC_UNUSED, GVariant *p G_GNUC_UNUSED, gpointer user_data)
{
  SplineWindow *win = spline_window_new (ADW_APPLICATION (user_data));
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
  g_application_quit (G_APPLICATION (user_data));
}

static void
spline_application_startup (GApplication *app)
{
  G_APPLICATION_CLASS (spline_application_parent_class)->startup (app);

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
    { "about", act_about, NULL, NULL, NULL, { 0 } },
    { "quit", act_quit, NULL, NULL, NULL, { 0 } },
  };
  g_action_map_add_action_entries (G_ACTION_MAP (app), app_actions, G_N_ELEMENTS (app_actions), app);

  GtkApplication *gapp = GTK_APPLICATION (app);
  const char *accels_new_tab[] = { "<Control>n", NULL };
  const char *accels_open[] = { "<Control>o", NULL };
  const char *accels_save[] = { "<Control>s", NULL };
  const char *accels_save_as[] = { "<Control><Shift>s", NULL };
  const char *accels_export[] = { "<Control><Shift>e", NULL };
  const char *accels_close_tab[] = { "<Control>w", NULL };
  const char *accels_undo[] = { "<Control>z", NULL };
  const char *accels_redo[] = { "<Control><Shift>z", "<Control>y", NULL };
  const char *accels_cut[] = { "<Control>x", NULL };
  const char *accels_copy[] = { "<Control>c", NULL };
  const char *accels_paste[] = { "<Control>v", NULL };
  const char *accels_dup[] = { "<Control>d", NULL };
  const char *accels_sel_all[] = { "<Control>a", NULL };
  const char *accels_grp[] = { "<Control>g", NULL };
  const char *accels_ungrp[] = { "<Control><Shift>g", NULL };
  const char *accels_zin[] = { "<Control>plus", "<Control>equal", NULL };
  const char *accels_zout[] = { "<Control>minus", NULL };
  const char *accels_zfit[] = { "<Control>0", NULL };
  const char *accels_z100[] = { "<Control>1", NULL };
  const char *accels_side[] = { "<Control>l", NULL };
  const char *accels_xml[] = { "F12", NULL };
  const char *accels_short[] = { "<Control>question", NULL };
  const char *accels_quit[] = { "<Control>q", NULL };

  gtk_application_set_accels_for_action (gapp, "win.new-tab", accels_new_tab);
  gtk_application_set_accels_for_action (gapp, "win.open", accels_open);
  gtk_application_set_accels_for_action (gapp, "win.save", accels_save);
  gtk_application_set_accels_for_action (gapp, "win.save-as", accels_save_as);
  gtk_application_set_accels_for_action (gapp, "win.export-png", accels_export);
  gtk_application_set_accels_for_action (gapp, "win.close-tab", accels_close_tab);
  gtk_application_set_accels_for_action (gapp, "win.undo", accels_undo);
  gtk_application_set_accels_for_action (gapp, "win.redo", accels_redo);
  gtk_application_set_accels_for_action (gapp, "win.cut", accels_cut);
  gtk_application_set_accels_for_action (gapp, "win.copy", accels_copy);
  gtk_application_set_accels_for_action (gapp, "win.paste", accels_paste);
  gtk_application_set_accels_for_action (gapp, "win.duplicate", accels_dup);
  gtk_application_set_accels_for_action (gapp, "win.select-all", accels_sel_all);
  gtk_application_set_accels_for_action (gapp, "win.group", accels_grp);
  gtk_application_set_accels_for_action (gapp, "win.ungroup", accels_ungrp);
  gtk_application_set_accels_for_action (gapp, "win.zoom-in", accels_zin);
  gtk_application_set_accels_for_action (gapp, "win.zoom-out", accels_zout);
  gtk_application_set_accels_for_action (gapp, "win.zoom-fit", accels_zfit);
  gtk_application_set_accels_for_action (gapp, "win.zoom-100", accels_z100);
  gtk_application_set_accels_for_action (gapp, "win.toggle-sidebar", accels_side);
  gtk_application_set_accels_for_action (gapp, "win.toggle-xml", accels_xml);
  gtk_application_set_accels_for_action (gapp, "win.shortcuts", accels_short);
  gtk_application_set_accels_for_action (gapp, "app.quit", accels_quit);
}

static void
spline_application_activate (GApplication *app)
{
  GtkWindow *win = gtk_application_get_active_window (GTK_APPLICATION (app));
  if (!win)
    win = GTK_WINDOW (spline_window_new (ADW_APPLICATION (app)));
  gtk_window_present (win);
}

static void
spline_application_open (GApplication *app,
                         GFile **files,
                         gint n_files,
                         const gchar *hint G_GNUC_UNUSED)
{
  GtkWindow *win = gtk_application_get_active_window (GTK_APPLICATION (app));
  if (!win)
    win = GTK_WINDOW (spline_window_new_empty (ADW_APPLICATION (app)));

  for (gint i = 0; i < n_files; i++)
    spline_window_open_file (SPLINE_WINDOW (win), files[i]);

  if (adw_tab_view_get_n_pages (spline_window_get_tab_view (SPLINE_WINDOW (win))) == 0)
    spline_window_add_new_tab (SPLINE_WINDOW (win), NULL);

  gtk_window_present (win);
}

static void
spline_application_class_init (SplineApplicationClass *klass)
{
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
