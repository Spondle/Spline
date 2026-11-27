#pragma once

#include <adwaita.h>
#include "spline-document.h"

G_BEGIN_DECLS

#define SPLINE_TYPE_INSPECTOR (spline_inspector_get_type ())
G_DECLARE_FINAL_TYPE (SplineInspector, spline_inspector, SPLINE, INSPECTOR, AdwBin)

SplineInspector *spline_inspector_new (SplineDocument *doc);
void             spline_inspector_refresh (SplineInspector *self, SplineDocument *doc, GHashTable *selection);

G_END_DECLS
