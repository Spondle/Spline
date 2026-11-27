# Spline

A fast, GNOME-native SVG vector editor written in **C** with **GTK 4**, **Libadwaita**, **Cairo**, **PangoCairo**, and **libxml2**, matching the UI architecture and aesthetic of **Paint**.

## Features

- **GNOME Adwaita Multi-Tab UI**: `AdwHeaderBar`, `AdwSplitButton` (Open + Recent SVGs), `AdwTabBar` & `AdwTabOverview`, Theme selector circles (Follow System / Light / Dark), floating bottom OSD tool pill, top-left coordinates HUD, and collapsible Properties & Layers sidebar.
- **13 Vector Tools**:
  - **Select (`V`)**: Click, Shift+click, marquee select, drag with smart alignment guides, 8-handle resize (`Shift` preserves aspect), rotation handle (`Shift` snaps 15°).
  - **Edit Nodes (`A`)**: Drag Bézier anchors & handles (`Alt` breaks symmetry), double-click path segment to split/insert node, double-click anchor to toggle smooth/corner, `Delete` removes node.
  - **Shapes**: Rectangle (`R`), Rounded Rectangle (`U`), Ellipse (`O`), Line (`L`), Polygon (`P`), and Star (`S`).
  - **Pen (`B`)** (cubic Bézier paths), **Freehand Pencil (`N`)** (RDP simplify + Catmull-Rom smoothing), **Text (`T`)** (inline popover + font/size/bold/italic), **Eyedropper (`I`)**, and **Pan (`H` / `Space` / Middle-click)**.
- **Fills, Gradients & Strokes**: Quick Adwaita color palette popover (Left-click = Fill, Right-click = Stroke), Solid / Linear Gradient / Radial Gradient fills, dash patterns, line caps, and arrowheads (`arrow`, `dot`, `diamond`).
- **Layers, Arrangement & Live XML (`F12`)**: Multi-layer visibility/lock/reorder, Group/Ungroup, Align (`L/C/R/T/M/B`), Convert to Path, two-way SVG XML source editor, SVG Open/Save/Import, and `0.5×`–`4×` PNG export.

## Building & Running

```bash
meson setup build
meson compile -C build
./build/spline
```

## Testing

```bash
meson test -C build -v
```
