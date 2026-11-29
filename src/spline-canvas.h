#pragma once

#include <adwaita.h>
#include "spline-renderer.h"

G_BEGIN_DECLS

#define SPLINE_TYPE_CANVAS (spline_canvas_get_type ())
G_DECLARE_FINAL_TYPE (SplineCanvas, spline_canvas, SPLINE, CANVAS, GtkDrawingArea)

typedef struct {
  SplineToolId id;
  const char *label;
  const char *icon_name;
  const char *shortcut;
  const char *hint;
} SplineToolSpec;

const SplineToolSpec *spline_canvas_get_tool_specs (int *out_count);
const SplineToolSpec *spline_canvas_get_tool_spec (SplineToolId id);

SplineCanvas *    spline_canvas_new (SplineDocument *doc);
void              spline_canvas_set_document (SplineCanvas *self, SplineDocument *doc, gboolean fit);
SplineDocument *  spline_canvas_get_document (SplineCanvas *self);

void              spline_canvas_set_active_tool (SplineCanvas *self, SplineToolId tool_id);
SplineToolId      spline_canvas_get_active_tool (SplineCanvas *self);

SplineViewport *  spline_canvas_get_viewport (SplineCanvas *self);
double            spline_canvas_get_zoom (SplineCanvas *self);
void              spline_canvas_set_zoom (SplineCanvas *self, double zoom);
void              spline_canvas_zoom_to_fit (SplineCanvas *self);

GHashTable *      spline_canvas_get_selection (SplineCanvas *self);
void              spline_canvas_set_selection (SplineCanvas *self, GHashTable *ids);
void              spline_canvas_select_single (SplineCanvas *self, const char *id);
void              spline_canvas_clear_selection (SplineCanvas *self);
void              spline_canvas_open_text_popover (SplineCanvas *self, SplineElement *el);

void              spline_canvas_set_poly_sides (SplineCanvas *self, int sides);
int               spline_canvas_get_poly_sides (SplineCanvas *self);
void              spline_canvas_set_star_points (SplineCanvas *self, int points);
int               spline_canvas_get_star_points (SplineCanvas *self);
void              spline_canvas_set_star_inner (SplineCanvas *self, double ratio);
double            spline_canvas_get_star_inner (SplineCanvas *self);

void              spline_canvas_set_text_defaults (SplineCanvas *self,
                                                   const char *font_family,
                                                   double font_size,
                                                   gboolean bold,
                                                   gboolean italic,
                                                   SplineTextAlign align,
                                                   gboolean outline,
                                                   gboolean fill);
void              spline_canvas_get_text_defaults (SplineCanvas *self,
                                                   const char **font_family,
                                                   double *font_size,
                                                   gboolean *bold,
                                                   gboolean *italic,
                                                   SplineTextAlign *align,
                                                   gboolean *outline,
                                                   gboolean *fill);

void              spline_canvas_emit_document_changed (SplineCanvas *self);

G_END_DECLS
