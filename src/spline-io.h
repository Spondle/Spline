#pragma once

#include <gio/gio.h>
#include "spline-document.h"

G_BEGIN_DECLS

GPtrArray *     spline_io_parse_path_d (const char *d); /* SplineSubPath* */
char *          spline_io_subpaths_to_d (const GPtrArray *subpaths);

char *          spline_io_export_svg (const SplineDocument *doc);
SplineDocument *spline_io_import_svg_text (const char *xml, gsize len, GError **error);
SplineDocument *spline_io_import_svg_file (GFile *file, GError **error);

gboolean        spline_io_save_svg_file (const SplineDocument *doc, GFile *file, GError **error);
gboolean        spline_io_export_png (const SplineDocument *doc,
                                      const char *path,
                                      double scale,
                                      const char *bg_override,
                                      GError **error);

G_END_DECLS
