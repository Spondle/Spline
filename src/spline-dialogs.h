#pragma once

#include <adwaita.h>
#include "spline-document.h"

G_BEGIN_DECLS

typedef void (*SplineNewDocCb) (double width, double height, const char *bg, gpointer user_data);
typedef void (*SplineResizeCb) (double width, double height, const char *bg, double grid, gpointer user_data);
typedef void (*SplineExportedCb) (const char *path, gpointer user_data);

void spline_dialog_new_preset (GtkWidget *parent, SplineNewDocCb cb, gpointer user_data);
void spline_dialog_resize_canvas (GtkWidget *parent, const SplineDocument *doc, SplineResizeCb cb, gpointer user_data);
void spline_dialog_export_png (GtkWidget *parent, SplineDocument *doc, SplineExportedCb cb, gpointer user_data);
void spline_dialog_shortcuts (GtkWidget *parent);

G_END_DECLS
