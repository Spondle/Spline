#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "spline-document.h"
#include "spline-geometry.h"
#include "spline-io.h"
#include "spline-preferences.h"
#include "spline-renderer.h"

static void
test_geometry (void)
{
  SplineTransform tf = spline_transform_multiply (
      spline_transform_translate (20.0, 30.0),
      spline_transform_rotate (90.0, 0.0, 0.0));
  SplineTransform inv = spline_transform_invert (tf);
  double x, y, rx, ry;
  spline_transform_apply (tf, 10.0, 5.0, &x, &y);
  spline_transform_apply (inv, x, y, &rx, &ry);
  g_assert_cmpfloat_with_epsilon (rx, 10.0, 1e-5);
  g_assert_cmpfloat_with_epsilon (ry, 5.0, 1e-5);

  SplineTransform parsed = spline_transform_from_svg ("translate(10, 20) scale(2, 3)");
  spline_transform_apply (parsed, 4.0, 5.0, &x, &y);
  g_assert_cmpfloat_with_epsilon (x, 18.0, 1e-5);
  g_assert_cmpfloat_with_epsilon (y, 35.0, 1e-5);

  SplinePoint p0 = { 0, 0 }, p1 = { 0, 100 }, p2 = { 100, 100 }, p3 = { 100, 0 };
  SplinePoint mid = spline_eval_cubic (p0, p1, p2, p3, 0.5);
  g_assert_cmpfloat_with_epsilon (mid.x, 50.0, 1e-6);
  g_assert_cmpfloat_with_epsilon (mid.y, 75.0, 1e-6);

  SplinePoint L[4], R[4];
  spline_split_cubic (p0, p1, p2, p3, 0.5, L, R);
  g_assert_cmpfloat_with_epsilon (L[3].x, mid.x, 1e-6);
  g_assert_cmpfloat_with_epsilon (R[0].y, mid.y, 1e-6);

  SplineRect bb = spline_cubic_bbox (p0, p1, p2, p3);
  g_assert_cmpfloat_with_epsilon (bb.x, 0.0, 1e-6);
  g_assert_cmpfloat_with_epsilon (bb.w, 100.0, 1e-6);
  g_assert_cmpfloat_with_epsilon (bb.h, 75.0, 1e-3);

  SplinePoint pts[5] = { { 0, 0 }, { 5, 0.2 }, { 10, 0 }, { 20, 10 }, { 30, 0 } };
  g_autoptr (GArray) simp = spline_rdp_simplify (pts, 5, 1.0);
  g_assert_cmpuint (simp->len, <, 5);
  g_autoptr (GArray) fit = spline_fit_smooth_bezier ((const SplinePoint *) simp->data, simp->len, 0.2);
  g_assert_cmpuint (fit->len, ==, simp->len);

  SplineColor col;
  g_assert_true (spline_color_from_svg ("#3584e4", &col));
  char hex[16];
  spline_color_to_hex (col, FALSE, hex, sizeof (hex));
  g_assert_cmpstr (hex, ==, "#3584e4");
  g_assert_true (spline_color_from_svg ("rgb(255, 0, 128)", &col));
  spline_color_to_hex (col, FALSE, hex, sizeof (hex));
  g_assert_cmpstr (hex, ==, "#ff0080");
  g_assert_false (spline_color_from_svg ("none", &col));
}

static void
test_document_and_history (void)
{
  SplineDocument *doc = spline_document_new (800.0, 600.0, "transparent");
  SplineElement *r1 = spline_element_new (SPLINE_ELEM_RECT, "r1");
  r1->data.rect.x = 10; r1->data.rect.y = 10; r1->data.rect.width = 40; r1->data.rect.height = 40;
  spline_document_add_element (doc, r1, NULL);

  SplineElement *r2 = spline_element_new (SPLINE_ELEM_RECT, "r2");
  r2->data.rect.x = 100; r2->data.rect.y = 80; r2->data.rect.width = 60; r2->data.rect.height = 40;
  spline_document_add_element (doc, r2, NULL);

  SplineElement *r3 = spline_element_new (SPLINE_ELEM_POLYGON, "r3");
  r3->data.poly.cx = 220; r3->data.poly.cy = 180; r3->data.poly.rx = 30; r3->data.poly.ry = 30;
  r3->data.poly.sides = 5; r3->data.poly.is_star = TRUE;
  spline_document_add_element (doc, r3, NULL);

  static const int test_sides[] = { 3, 4, 5, 6, 8 };
  for (gsize i = 0; i < G_N_ELEMENTS (test_sides); i++) {
    SplineElement *poly = spline_element_new (SPLINE_ELEM_POLYGON, "tp");
    poly->data.poly.sides = test_sides[i];
    poly->data.poly.is_star = FALSE;
    g_autoptr (GArray) v = spline_polygon_compute_vertices (poly);
    g_assert_cmpuint (v->len, ==, (guint) test_sides[i]);
    poly->data.poly.is_star = TRUE;
    g_autoptr (GArray) sv = spline_polygon_compute_vertices (poly);
    g_assert_cmpuint (sv->len, ==, (guint) (test_sides[i] * 2));
    spline_element_free (poly);
  }

  g_assert_true (spline_element_hit_test (r1, 25.0, 25.0, 4.0, NULL));
  g_assert_false (spline_element_hit_test (r1, 200.0, 200.0, 4.0, NULL));
  g_assert_true (spline_element_hit_test (r3, 220.0, 180.0, 4.0, NULL));

  SplineElement *p = spline_element_to_path (r1);
  g_assert_nonnull (p);
  g_assert_cmpint (p->type, ==, SPLINE_ELEM_PATH);
  spline_element_free (p);

  g_autoptr (GHashTable) sel = g_hash_table_new (g_str_hash, g_str_equal);
  g_hash_table_add (sel, (gpointer) "r1");
  g_hash_table_add (sel, (gpointer) "r2");
  g_assert_true (spline_document_align (doc, sel, "left"));
  g_assert_cmpfloat_with_epsilon (spline_element_world_bbox (r2, NULL).x,
                                  spline_element_world_bbox (r1, NULL).x, 1e-5);

  g_autoptr (GHashTable) grp_ids = g_hash_table_new (g_str_hash, g_str_equal);
  g_hash_table_add (grp_ids, (gpointer) "r2");
  g_hash_table_add (grp_ids, (gpointer) "r3");
  SplineElement *grp = spline_document_group (doc, grp_ids);
  g_assert_nonnull (grp);
  g_autoptr (GPtrArray) rel = spline_document_ungroup (doc, grp->id);
  g_assert_cmpuint (rel->len, ==, 2);

  /* Undo / Redo */
  spline_document_push_undo (doc, "Move", NULL);
  SplineElement *cur_r1 = spline_document_find_element (doc, "r1");
  spline_element_translate (cur_r1, 25.0, 0.0);
  g_assert_cmpfloat_with_epsilon (cur_r1->data.rect.x, 35.0, 1e-5);
  g_autofree char *ulbl = spline_document_undo (doc);
  g_assert_cmpstr (ulbl, ==, "Move");
  g_assert_cmpfloat_with_epsilon (spline_document_find_element (doc, "r1")->data.rect.x, 10.0, 1e-5);
  g_autofree char *rlbl = spline_document_redo (doc);
  g_assert_cmpstr (rlbl, ==, "Move");
  g_assert_cmpfloat_with_epsilon (spline_document_find_element (doc, "r1")->data.rect.x, 35.0, 1e-5);

  /* Grid snap */
  doc->snap_to_grid = TRUE;
  doc->snap_to_objects = FALSE;
  doc->grid_size = 20.0;
  double sx, sy;
  spline_document_snap_point (doc, 23.0, 39.0, NULL, &sx, &sy, NULL);
  g_assert_cmpfloat_with_epsilon (sx, 20.0, 1e-5);
  g_assert_cmpfloat_with_epsilon (sy, 40.0, 1e-5);

  spline_document_free (doc);
}

static void
test_svg_io_and_render (void)
{
  SplineDocument *doc = spline_document_new (640.0, 480.0, "#ffffff");

  SplineElement *r = spline_element_new (SPLINE_ELEM_RECT, "r1");
  r->data.rect.x = 20; r->data.rect.y = 30; r->data.rect.width = 140; r->data.rect.height = 90;
  r->data.rect.rx = 12; r->data.rect.ry = 12;
  r->style.fill.kind = SPLINE_FILL_LINEAR;
  r->style.fill.linear.angle = 45.0;
  spline_document_add_element (doc, r, NULL);

  SplineElement *e = spline_element_new (SPLINE_ELEM_ELLIPSE, "e1");
  e->data.ellipse.cx = 260; e->data.ellipse.cy = 120; e->data.ellipse.rx = 50; e->data.ellipse.ry = 35;
  e->style.fill.kind = SPLINE_FILL_RADIAL;
  spline_document_add_element (doc, e, NULL);

  SplineElement *l = spline_element_new (SPLINE_ELEM_LINE, "l1");
  l->data.line.x1 = 30; l->data.line.y1 = 220; l->data.line.x2 = 200; l->data.line.y2 = 260;
  l->style.fill.kind = SPLINE_FILL_NONE;
  l->style.stroke.dash_preset = SPLINE_DASH_DASHED;
  l->style.stroke.marker_end = SPLINE_MARKER_ARROW;
  spline_document_add_element (doc, l, NULL);

  SplineElement *star = spline_element_new (SPLINE_ELEM_POLYGON, "p1");
  star->data.poly.cx = 360; star->data.poly.cy = 150; star->data.poly.rx = 45; star->data.poly.ry = 45;
  star->data.poly.sides = 6; star->data.poly.is_star = TRUE; star->data.poly.inner_ratio = 0.5;
  spline_document_add_element (doc, star, NULL);

  SplineElement *txt = spline_element_new (SPLINE_ELEM_TEXT, "t1");
  txt->data.text.x = 50; txt->data.text.y = 380;
  g_free (txt->data.text.text); txt->data.text.text = g_strdup ("Spline C");
  txt->data.text.bold = TRUE;
  spline_document_add_element (doc, txt, NULL);

  SplineElement *pl = spline_element_new (SPLINE_ELEM_PATH, "poly1");
  pl->style.fill.kind = SPLINE_FILL_NONE;
  pl->style.stroke.enabled = TRUE;
  SplineSubPath *pl_sp = spline_subpath_new (FALSE);
  SplinePathNode pl_n0 = { .x = 15, .y = 15 };
  SplinePathNode pl_n1 = { .x = 65, .y = 45 };
  SplinePathNode pl_n2 = { .x = 115, .y = 15 };
  g_array_append_val (pl_sp->nodes, pl_n0);
  g_array_append_val (pl_sp->nodes, pl_n1);
  g_array_append_val (pl_sp->nodes, pl_n2);
  g_ptr_array_add (pl->data.path.subpaths, pl_sp);
  spline_document_add_element (doc, pl, NULL);

  spline_document_add_layer (doc, "Overlay");
  SplineElement *r2 = spline_element_new (SPLINE_ELEM_RECT, "r2");
  r2->data.rect.x = 420; r2->data.rect.y = 300; r2->data.rect.width = 60; r2->data.rect.height = 60;
  spline_document_add_element (doc, r2, NULL);

  g_autofree char *xml = spline_io_export_svg (doc);
  g_autoptr (GError) err = NULL;
  SplineDocument *parsed = spline_io_import_svg_text (xml, strlen (xml), &err);
  g_assert_no_error (err);
  g_assert_nonnull (parsed);
  g_assert_cmpfloat_with_epsilon (parsed->width, 640.0, 1e-4);
  g_assert_cmpfloat_with_epsilon (parsed->height, 480.0, 1e-4);
  g_assert_cmpuint (parsed->layers->len, ==, 2);

  SplineElement *pr1 = spline_document_find_element (parsed, "r1");
  g_assert_nonnull (pr1);
  g_assert_cmpint (pr1->style.fill.kind, ==, SPLINE_FILL_LINEAR);
  g_assert_cmpfloat_with_epsilon (pr1->data.rect.rx, 12.0, 1e-4);

  SplineElement *pl1 = spline_document_find_element (parsed, "l1");
  g_assert_nonnull (pl1);
  g_assert_cmpint (pl1->style.stroke.marker_end, ==, SPLINE_MARKER_ARROW);
  g_assert_cmpint (pl1->style.stroke.dash_preset, ==, SPLINE_DASH_DASHED);

  SplineElement *pp1 = spline_document_find_element (parsed, "p1");
  g_assert_nonnull (pp1);
  g_assert_true (pp1->data.poly.is_star);
  g_assert_cmpint (pp1->data.poly.sides, ==, 6);

  g_assert_nonnull (strstr (xml, "<polyline"));

  SplineElement *pt1 = spline_document_find_element (parsed, "t1");
  g_assert_nonnull (pt1);
  g_assert_cmpstr (pt1->data.text.text, ==, "Spline C");
  g_assert_true (pt1->data.text.bold);

  SplineElement *ppl = spline_document_find_element (parsed, "poly1");
  g_assert_nonnull (ppl);
  g_assert_cmpint (ppl->type, ==, SPLINE_ELEM_PATH);
  g_assert_cmpuint (ppl->data.path.subpaths->len, ==, 1);
  SplineSubPath *ppl_sp = g_ptr_array_index (ppl->data.path.subpaths, 0);
  g_assert_false (ppl_sp->closed);
  g_assert_cmpuint (ppl_sp->nodes->len, ==, 3);
  g_assert_cmpfloat_with_epsilon (g_array_index (ppl_sp->nodes, SplinePathNode, 1).x, 65.0, 1e-4);
  g_assert_cmpfloat_with_epsilon (g_array_index (ppl_sp->nodes, SplinePathNode, 2).y, 15.0, 1e-4);

  /* Path d parser with arcs */
  const char *d = "M 10 10 L 50 10 h 20 v 30 C 70 60 50 80 30 80 S 10 60 10 40 Q 5 25 10 10 A 15 15 0 0 1 25 25 Z";
  g_autoptr (GPtrArray) sps = spline_io_parse_path_d (d);
  g_assert_cmpuint (sps->len, ==, 1);
  SplineSubPath *sp0 = g_ptr_array_index (sps, 0);
  g_assert_true (sp0->closed);
  g_assert_cmpuint (sp0->nodes->len, >=, 6);

  /* Headless Cairo workspace render */
  cairo_surface_t *surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 480, 360);
  cairo_t *cr = cairo_create (surf);
  SplineViewport vp; spline_viewport_init (&vp);
  SplineOverlayState *ov = spline_overlay_new ();
  g_hash_table_add (ov->selection, g_strdup ("r1"));
  spline_renderer_draw_workspace (cr, 480, 360, parsed, &vp, ov, FALSE);
  cairo_surface_flush (surf);
  const unsigned char *px = cairo_image_surface_get_data (surf);
  int non_uniform = 0;
  for (int i = 0; i < 480 * 360 * 4; i += 4) {
    if (px[i] != px[0] || px[i + 1] != px[1] || px[i + 2] != px[2]) {
      non_uniform = 1;
      break;
    }
  }
  g_assert_cmpint (non_uniform, ==, 1);
  spline_overlay_free (ov);
  cairo_destroy (cr);
  cairo_surface_destroy (surf);

  /* Export PNG */
  g_autofree char *tmp_png = NULL;
  int fd = g_file_open_tmp ("spline-test-XXXXXX.png", &tmp_png, &err);
  g_assert_no_error (err);
  g_close (fd, NULL);
  g_assert_true (spline_io_export_png (parsed, tmp_png, 1.5, "#ffffff", &err));
  g_assert_no_error (err);
  g_autofree char *png_bytes = NULL;
  gsize png_len = 0;
  g_assert_true (g_file_get_contents (tmp_png, &png_bytes, &png_len, NULL));
  g_assert_cmpuint (png_len, >, 500);
  g_assert_cmpint (memcmp (png_bytes, "\x89PNG\r\n\x1a\n", 8), ==, 0);
  g_unlink (tmp_png);

  spline_document_free (parsed);
  spline_document_free (doc);
}

static void
test_preferences_and_keybinds (void)
{
  g_autofree char *tmp_cfg = g_dir_make_tmp ("spline-prefs-test-XXXXXX", NULL);
  g_setenv ("XDG_CONFIG_HOME", tmp_cfg, TRUE);

  SplinePreferences *p = spline_preferences_load ();
  g_assert_nonnull (p);
  g_assert_cmpstr (spline_preferences_get_keybind (p, "win.tool-select"), ==, "v");
  g_assert_cmpstr (spline_preferences_get_keybind (p, "win.tool-polyline"), ==, "y");
  g_assert_cmpstr (spline_preferences_get_keybind (p, "win.tool-pen"), ==, "b");
  g_assert_cmpint (p->default_width, ==, 800);
  g_assert_cmpint (p->default_height, ==, 600);

  /* Customize & detect conflicts */
  spline_preferences_set_keybind (p, "win.tool-pen", "k");
  g_assert_cmpstr (spline_preferences_get_keybind (p, "win.tool-pen"), ==, "k");
  g_assert_true (spline_preferences_is_keybind_custom (p, "win.tool-pen"));
  g_assert_true (spline_preferences_has_custom_keybinds (p));

  const SplineKeybindSpec *c1 = spline_preferences_find_keybind_conflict (p, "win.tool-rect", "k");
  g_assert_nonnull (c1);
  g_assert_cmpstr (c1->id, ==, "win.tool-pen");
  g_assert_null (spline_preferences_find_keybind_conflict (p, "win.tool-pen", "k"));

  /* Local keybind matching */
  g_assert_cmpstr (spline_preferences_match_local_keybind (p, GDK_KEY_k, 0), ==, "win.tool-pen");
  g_assert_cmpstr (spline_preferences_match_local_keybind (p, GDK_KEY_K, 0), ==, "win.tool-pen");
  g_assert_null (spline_preferences_match_local_keybind (p, GDK_KEY_b, 0));

  /* Accel formatting */
  g_autofree char *lbl = spline_preferences_format_accel_label ("<Primary><Shift>z");
  g_assert_nonnull (strstr (lbl, "Ctrl"));
  g_assert_nonnull (strstr (lbl, "Shift"));
  g_assert_nonnull (strstr (lbl, "Z"));

  /* Save & reload */
  p->color_scheme = SPLINE_COLOR_SCHEME_DARK;
  p->default_width = 1280;
  p->show_toolbar = FALSE;
  spline_preferences_save (p);
  spline_preferences_free (p);

  SplinePreferences *p2 = spline_preferences_load ();
  g_assert_cmpint (p2->color_scheme, ==, SPLINE_COLOR_SCHEME_DARK);
  g_assert_cmpint (p2->default_width, ==, 1280);
  g_assert_false (p2->show_toolbar);
  g_assert_cmpstr (spline_preferences_get_keybind (p2, "win.tool-pen"), ==, "k");

  /* Reset single & reset all */
  spline_preferences_reset_keybind (p2, "win.tool-pen");
  g_assert_cmpstr (spline_preferences_get_keybind (p2, "win.tool-pen"), ==, "b");
  g_assert_false (spline_preferences_is_keybind_custom (p2, "win.tool-pen"));

  spline_preferences_set_keybind (p2, "win.tool-select", "q");
  spline_preferences_reset_all_keybinds (p2);
  g_assert_false (spline_preferences_has_custom_keybinds (p2));
  g_assert_cmpstr (spline_preferences_get_keybind (p2, "win.tool-select"), ==, "v");

  spline_preferences_free (p2);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/spline/geometry", test_geometry);
  g_test_add_func ("/spline/document_and_history", test_document_and_history);
  g_test_add_func ("/spline/svg_io_and_render", test_svg_io_and_render);
  g_test_add_func ("/spline/preferences_and_keybinds", test_preferences_and_keybinds);
  return g_test_run ();
}
