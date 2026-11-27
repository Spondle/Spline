#pragma once

#include <adwaita.h>
#include "spline-types.h"

G_BEGIN_DECLS

#define SPLINE_TYPE_APPLICATION (spline_application_get_type ())
G_DECLARE_FINAL_TYPE (SplineApplication, spline_application, SPLINE, APPLICATION, AdwApplication)

SplineApplication *spline_application_new (void);

G_END_DECLS
