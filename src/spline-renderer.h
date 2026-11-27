#pragma once

#include <cairo.h>
#include "spline-document.h"

G_BEGIN_DECLS

typedef struct {
  double zoom;
  double pan_x;
  double pan_y;
} SplineViewport;

typedef struct {
  GHashTable *selection; /* char* elem_id */
  char *hover_id;
  gboolean has_marquee;
  SplineRect marquee_rect;
  GArray *guides; /* SplineGuideLine */
  SplineToolId active_tool;
  char *editing_path_id;
  int selected_sp_idx;
  int selected_node_idx;
  /* Pen tool preview */
  GArray *pen_nodes; /* SplinePathNode */
  gboolean has_pen_cursor;
  SplinePoint pen_cursor_doc;
  gboolean pen_close_hover;
  /* Pencil live trace */
  GArray *pencil_points; /* SplinePoint */
  /* Live dimension badge */
  char *badge_text;
  SplinePoint badge_pos_doc;
} SplineOverlayState;

void spline_viewport_init (SplineViewport *vp);
void spline_viewport_doc_to_screen (const SplineViewport *vp, double dx, double dy, double *sx, double *sy);
void spline_viewport_screen_to_doc (const SplineViewport *vp, double sx, double sy, double *dx, double *dy);
void spline_viewport_zoom_at (SplineViewport *vp, double new_zoom, double sx, double sy);
void spline_viewport_fit (SplineViewport *vp, double doc_w, double doc_h, double view_w, double view_h, double margin);

SplineOverlayState *spline_overlay_new (void);
void                spline_overlay_free (SplineOverlayState *ov);

gboolean spline_renderer_combined_selection_bbox (const SplineDocument *doc,
                                                  GHashTable *selection,
                                                  SplineRect *out_bbox);

typedef struct {
  double x;
  double y;
} SplineHandlePos;

void spline_renderer_handle_positions (SplineRect bbox,
                                       const SplineViewport *vp,
                                       SplineHandlePos out_handles[9]); /* 0..7=nw,n,ne,e,se,s,sw,w, 8=rot */

void spline_renderer_draw_document (cairo_t *cr, const SplineDocument *doc, const char *bg_override);

void spline_renderer_draw_workspace (cairo_t *cr,
                                     int width,
                                     int height,
                                     const SplineDocument *doc,
                                     const SplineViewport *vp,
                                     const SplineOverlayState *ov,
                                     gboolean dark_mode);

G_END_DECLS
