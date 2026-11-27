#pragma once

#include <adwaita.h>
#include "spline-canvas.h"

G_BEGIN_DECLS

#define SPLINE_TYPE_CANVAS_PAGE (spline_canvas_page_get_type ())
G_DECLARE_FINAL_TYPE (SplineCanvasPage, spline_canvas_page, SPLINE, CANVAS_PAGE, AdwBin)

SplineCanvasPage *spline_canvas_page_new (SplineDocument *doc);
SplineCanvas *    spline_canvas_page_get_canvas (SplineCanvasPage *self);
SplineDocument *  spline_canvas_page_get_document (SplineCanvasPage *self);
void              spline_canvas_page_set_document (SplineCanvasPage *self, SplineDocument *doc, gboolean fit);

void              spline_canvas_page_set_sidebar_visible (SplineCanvasPage *self, gboolean visible);
gboolean          spline_canvas_page_get_sidebar_visible (SplineCanvasPage *self);
void              spline_canvas_page_set_osd_visible (SplineCanvasPage *self, gboolean visible);
gboolean          spline_canvas_page_get_osd_visible (SplineCanvasPage *self);
void              spline_canvas_page_set_xml_mode (SplineCanvasPage *self, gboolean xml_mode);
gboolean          spline_canvas_page_get_xml_mode (SplineCanvasPage *self);
GtkTextView *     spline_canvas_page_get_xml_view (SplineCanvasPage *self);
gboolean          spline_canvas_page_apply_xml (SplineCanvasPage *self, gboolean exit_xml_mode);

void              spline_canvas_page_sync_controls (SplineCanvasPage *self);
void              spline_canvas_page_toast (SplineCanvasPage *self, const char *msg);
char *            spline_canvas_page_dup_title (SplineCanvasPage *self);
char *            spline_canvas_page_dup_subtitle (SplineCanvasPage *self);

G_END_DECLS
