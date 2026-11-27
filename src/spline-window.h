#pragma once

#include <adwaita.h>
#include "spline-canvas-page.h"

G_BEGIN_DECLS

#define SPLINE_TYPE_WINDOW (spline_window_get_type ())
G_DECLARE_FINAL_TYPE (SplineWindow, spline_window, SPLINE, WINDOW, AdwApplicationWindow)

SplineWindow *spline_window_new (AdwApplication *app);
SplineWindow *spline_window_new_empty (AdwApplication *app);
AdwTabPage *  spline_window_add_new_tab (SplineWindow *self, SplineDocument *doc);
void          spline_window_open_file (SplineWindow *self, GFile *file);
AdwTabView *  spline_window_get_tab_view (SplineWindow *self);
void          spline_window_sync_state (SplineWindow *self);
void          spline_window_apply_preferences (SplineWindow *self);
void          spline_window_apply_startup_sizing (SplineWindow *self);
void          spline_window_save_window_state (SplineWindow *self);

G_END_DECLS
