#pragma once

#include <gio/gio.h>
#include "spline-types.h"

G_BEGIN_DECLS

/* Style & Element lifecycle */
void           spline_style_init_default (SplineStyle *st);
void           spline_style_copy (const SplineStyle *src, SplineStyle *dst);
void           spline_style_clear (SplineStyle *st);

SplineSubPath *spline_subpath_new (gboolean closed);
SplineSubPath *spline_subpath_copy (const SplineSubPath *sp);
void           spline_subpath_free (SplineSubPath *sp);

SplineElement *spline_element_new (SplineElementType type, const char *id);
SplineElement *spline_element_copy (const SplineElement *el);
void           spline_element_free (SplineElement *el);
const char *   spline_element_type_label (const SplineElement *el);

SplineLayer *  spline_layer_new (const char *id, const char *name);
SplineLayer *  spline_layer_copy (const SplineLayer *layer);
void           spline_layer_free (SplineLayer *layer);

/* Element geometry & transforms */
SplineRect      spline_element_local_bbox (const SplineElement *el);
SplineTransform spline_element_get_transform (const SplineElement *el);
SplineRect      spline_element_world_bbox (const SplineElement *el, const SplineTransform *parent_tf);
void            spline_element_translate (SplineElement *el, double dx, double dy);
void            spline_element_resize_to_bbox (SplineElement *el, SplineRect new_bbox);
gboolean        spline_element_hit_test (const SplineElement *el, double x, double y, double tol, const SplineTransform *parent_tf);
SplineElement * spline_element_to_path (const SplineElement *el);
GArray *        spline_polygon_compute_vertices (const SplineElement *el); /* SplinePoint */
void            spline_text_measure (const char *text,
                                     const char *font_family,
                                     double font_size,
                                     gboolean bold,
                                     gboolean italic,
                                     double *out_w,
                                     double *out_h);

/* Document model */
struct _SplineDocument {
  double width;
  double height;
  char *background; /* "transparent" or hex color */
  GPtrArray *layers; /* SplineLayer* */
  char *active_layer_id;
  double grid_size;
  gboolean show_grid;
  gboolean snap_to_grid;
  gboolean snap_to_objects;
  GFile *file;
  gboolean modified;
  SplineStyle default_style;
  int id_counter;

  /* Undo / Redo stacks */
  GPtrArray *undo_stack;
  GPtrArray *redo_stack;
};

SplineDocument *spline_document_new (double width, double height, const char *background);
void            spline_document_free (SplineDocument *doc);

double          spline_document_get_width (const SplineDocument *doc);
double          spline_document_get_height (const SplineDocument *doc);
const char *    spline_document_get_background (const SplineDocument *doc);
GFile *         spline_document_get_file (const SplineDocument *doc);
void            spline_document_set_file (SplineDocument *doc, GFile *file);
gboolean        spline_document_get_modified (const SplineDocument *doc);
void            spline_document_set_modified (SplineDocument *doc, gboolean mod);

char *          spline_document_next_id (SplineDocument *doc, const char *prefix);
SplineLayer *   spline_document_get_active_layer (SplineDocument *doc);
SplineLayer *   spline_document_add_layer (SplineDocument *doc, const char *name);
gboolean        spline_document_remove_layer (SplineDocument *doc, const char *layer_id);

SplineElement * spline_document_add_element (SplineDocument *doc, SplineElement *el, const char *layer_id);
SplineElement * spline_document_find_element (const SplineDocument *doc, const char *id);
SplineLayer *   spline_document_find_layer_of (const SplineDocument *doc, const char *elem_id);
int             spline_document_remove_elements (SplineDocument *doc, GHashTable *ids);
SplineElement * spline_document_hit_test (const SplineDocument *doc, double x, double y, double tol);
GPtrArray *     spline_document_elements_in_rect (const SplineDocument *doc, SplineRect rect); /* unowned SplineElement* */

gboolean        spline_document_z_order (SplineDocument *doc, GHashTable *ids, const char *action);
gboolean        spline_document_align (SplineDocument *doc, GHashTable *ids, const char *mode);
gboolean        spline_document_distribute (SplineDocument *doc, GHashTable *ids, char axis);
SplineElement * spline_document_group (SplineDocument *doc, GHashTable *ids);
GPtrArray *     spline_document_ungroup (SplineDocument *doc, const char *group_id); /* char* ids */
GPtrArray *     spline_document_duplicate (SplineDocument *doc, GHashTable *ids, double dx, double dy); /* char* ids */
GPtrArray *     spline_document_convert_to_path (SplineDocument *doc, GHashTable *ids); /* char* ids */

void            spline_document_snap_point (const SplineDocument *doc,
                                            double x,
                                            double y,
                                            GHashTable *exclude_ids,
                                            double *out_x,
                                            double *out_y,
                                            GArray *out_guides);
void            spline_document_snap_rect_move (const SplineDocument *doc,
                                                SplineRect rect,
                                                GHashTable *exclude_ids,
                                                double *out_dx,
                                                double *out_dy,
                                                GArray *out_guides);

/* Undo / Redo */
void            spline_document_push_undo (SplineDocument *doc, const char *label, const char *coalesce_key);
char *          spline_document_undo (SplineDocument *doc);
char *          spline_document_redo (SplineDocument *doc);
gboolean        spline_document_can_undo (const SplineDocument *doc);
gboolean        spline_document_can_redo (const SplineDocument *doc);
const char *    spline_document_undo_label (const SplineDocument *doc);
const char *    spline_document_redo_label (const SplineDocument *doc);
void            spline_document_clear_history (SplineDocument *doc);

G_END_DECLS
