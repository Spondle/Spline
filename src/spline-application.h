#pragma once

#include <adwaita.h>
#include "spline-preferences.h"
#include "spline-types.h"

G_BEGIN_DECLS

#define SPLINE_TYPE_APPLICATION (spline_application_get_type ())
G_DECLARE_FINAL_TYPE (SplineApplication, spline_application, SPLINE, APPLICATION, AdwApplication)

SplineApplication *spline_application_new (void);
SplinePreferences *spline_application_get_preferences (SplineApplication *self);

G_END_DECLS
