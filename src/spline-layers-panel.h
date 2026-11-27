#pragma once

#include <adwaita.h>
#include "spline-document.h"

G_BEGIN_DECLS

#define SPLINE_TYPE_LAYERS_PANEL (spline_layers_panel_get_type ())
G_DECLARE_FINAL_TYPE (SplineLayersPanel, spline_layers_panel, SPLINE, LAYERS_PANEL, GtkBox)

SplineLayersPanel *spline_layers_panel_new (SplineDocument *doc);
void               spline_layers_panel_refresh (SplineLayersPanel *self,
                                                SplineDocument *doc,
                                                GHashTable *selection);

G_END_DECLS
