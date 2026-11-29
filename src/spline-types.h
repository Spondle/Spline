#pragma once

#include <glib.h>

G_BEGIN_DECLS

#define SPLINE_APP_ID      "io.github.spondle.Spline"
#define SPLINE_APP_NAME    "Spline"
#define SPLINE_APP_VERSION "0.1.0"

typedef struct {
  double x;
  double y;
} SplinePoint;

typedef struct {
  double x;
  double y;
  double w;
  double h;
} SplineRect;

typedef struct {
  double a;
  double b;
  double c;
  double d;
  double e;
  double f;
} SplineTransform;

typedef struct {
  double r;
  double g;
  double b;
  double a;
} SplineColor;

typedef struct {
  double offset;
  SplineColor color;
} SplineGradStop;

typedef enum {
  SPLINE_FILL_NONE = 0,
  SPLINE_FILL_SOLID,
  SPLINE_FILL_LINEAR,
  SPLINE_FILL_RADIAL
} SplineFillKind;

typedef enum {
  SPLINE_CAP_BUTT = 0,
  SPLINE_CAP_ROUND,
  SPLINE_CAP_SQUARE
} SplineLineCap;

typedef enum {
  SPLINE_JOIN_MITER = 0,
  SPLINE_JOIN_ROUND,
  SPLINE_JOIN_BEVEL
} SplineLineJoin;

typedef enum {
  SPLINE_DASH_SOLID = 0,
  SPLINE_DASH_DASHED,
  SPLINE_DASH_DOTTED,
  SPLINE_DASH_DASH_DOT
} SplineDashPreset;

typedef enum {
  SPLINE_MARKER_NONE = 0,
  SPLINE_MARKER_ARROW,
  SPLINE_MARKER_DOT,
  SPLINE_MARKER_DIAMOND
} SplineMarkerType;

typedef enum {
  SPLINE_TEXT_LEFT = 0,
  SPLINE_TEXT_CENTER,
  SPLINE_TEXT_RIGHT
} SplineTextAlign;

typedef enum {
  SPLINE_ELEM_RECT = 0,
  SPLINE_ELEM_ELLIPSE,
  SPLINE_ELEM_LINE,
  SPLINE_ELEM_POLYGON,
  SPLINE_ELEM_PATH,
  SPLINE_ELEM_TEXT,
  SPLINE_ELEM_GROUP
} SplineElementType;

typedef enum {
  SPLINE_TOOL_SELECT = 0,
  SPLINE_TOOL_NODE,
  SPLINE_TOOL_RECT,
  SPLINE_TOOL_ROUNDED_RECT,
  SPLINE_TOOL_ELLIPSE,
  SPLINE_TOOL_LINE,
  SPLINE_TOOL_POLYLINE,
  SPLINE_TOOL_POLYGON,
  SPLINE_TOOL_STAR,
  SPLINE_TOOL_PEN,
  SPLINE_TOOL_PENCIL,
  SPLINE_TOOL_TEXT,
  SPLINE_TOOL_EYEDROPPER,
  SPLINE_TOOL_PAN,
  SPLINE_TOOL_COUNT
} SplineToolId;

typedef struct {
  double angle;
  GArray *stops; /* SplineGradStop */
} SplineLinearGrad;

typedef struct {
  double cx;
  double cy;
  double r;
  GArray *stops; /* SplineGradStop */
} SplineRadialGrad;

typedef struct {
  SplineFillKind kind;
  SplineColor color;
  SplineLinearGrad linear;
  SplineRadialGrad radial;
} SplineFillStyle;

typedef struct {
  gboolean enabled;
  SplineColor color;
  double width;
  double opacity;
  SplineLineCap linecap;
  SplineLineJoin linejoin;
  SplineDashPreset dash_preset;
  SplineMarkerType marker_start;
  SplineMarkerType marker_end;
} SplineStrokeStyle;

typedef struct {
  SplineFillStyle fill;
  SplineStrokeStyle stroke;
  double opacity;
} SplineStyle;

typedef struct {
  double x;
  double y;
  gboolean has_in;
  double in_x;
  double in_y;
  gboolean has_out;
  double out_x;
  double out_y;
  gboolean smooth;
} SplinePathNode;

typedef struct {
  GArray *nodes; /* SplinePathNode */
  gboolean closed;
} SplineSubPath;

typedef struct _SplineElement SplineElement;

struct _SplineElement {
  SplineElementType type;
  char *id;
  char *name;
  gboolean visible;
  gboolean locked;
  SplineStyle style;
  double rotation;
  gboolean flip_x;
  gboolean flip_y;
  gboolean has_extra_transform;
  SplineTransform extra_transform;

  union {
    struct {
      double x, y, width, height, rx, ry;
    } rect;
    struct {
      double cx, cy, rx, ry;
    } ellipse;
    struct {
      double x1, y1, x2, y2;
    } line;
    struct {
      double cx, cy, rx, ry;
      int sides;
      gboolean is_star;
      double inner_ratio;
    } poly;
    struct {
      GPtrArray *subpaths; /* SplineSubPath* */
    } path;
    struct {
      double x, y;
      char *text;
      char *font_family;
      double font_size;
      gboolean bold;
      gboolean italic;
      SplineTextAlign align;
    } text;
    struct {
      GPtrArray *children; /* SplineElement* */
    } group;
  } data;
};

typedef struct {
  char *id;
  char *name;
  gboolean visible;
  gboolean locked;
  GPtrArray *children; /* SplineElement* */
} SplineLayer;

typedef struct {
  char orientation; /* 'v' or 'h' */
  double pos;
  double start;
  double end;
} SplineGuideLine;

typedef struct _SplineDocument SplineDocument;

typedef struct {
  const char *name;
  const char *hex;
} SplinePaletteEntry;

static const SplinePaletteEntry SPLINE_ADWAITA_PALETTE[] = {
  { "Blue", "#3584e4" },
  { "Sky", "#62a0ea" },
  { "Teal", "#2190a4" },
  { "Green", "#33d17a" },
  { "Lime", "#57e389" },
  { "Yellow", "#f6d32d" },
  { "Orange", "#ff7800" },
  { "Red", "#e01b24" },
  { "Purple", "#9141ac" },
  { "Violet", "#c061cb" },
  { "Brown", "#986a44" },
  { "White", "#ffffff" },
  { "Light Gray", "#deddda" },
  { "Slate", "#77767b" },
  { "Dark", "#241f31" },
  { "Black", "#000000" },
};

#define SPLINE_N_PALETTE ((int) G_N_ELEMENTS (SPLINE_ADWAITA_PALETTE))

G_END_DECLS
