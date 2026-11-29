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

To install locally for your user (adds the app & icon to GNOME's app launcher):

```bash
meson setup --reconfigure build --prefix="$HOME/.local"
meson install -C build
```

## Packaging & Updates

### Flatpak (Cross-distro + GNOME Software)

1. Build and install locally with `flatpak-builder`:
   ```bash
   sudo dnf install flatpak-builder
   flatpak install flathub org.gnome.Sdk//51
   flatpak-builder --user --install --force-clean build-flatpak packaging/flatpak/io.github.spondle.Spline.yml
   ```
2. Automated GitHub Releases: pushing a version tag (`git tag v0.1.0 && git push origin v0.1.0`) triggers [ci-release.yml](.github/workflows/ci-release.yml) to build and attach `io.github.spondle.Spline.flatpak`, `.rpm`, and `.deb` packages to a GitHub Release. Users can double-click the Flatpak in GNOME Software or run:
   ```bash
   flatpak install --user io.github.spondle.Spline.flatpak
   ```

### Fedora / RPM (COPR or local `rpmbuild`)

```bash
sudo dnf install rpm-build meson gcc gtk4-devel libadwaita-devel cairo-devel pango-devel libxml2-devel appstream desktop-file-utils
VERSION=$(rpmspec -q --qf '%{version}\n' --srpm packaging/rpm/spline.spec | head -n1)
mkdir -p ~/rpmbuild/SOURCES ~/rpmbuild/SPECS
tar --exclude=.git --exclude=build --exclude=dist-rpm --exclude=dist-deb \
  --transform="s,^\.,Spline-${VERSION}," \
  -czf ~/rpmbuild/SOURCES/Spline-${VERSION}.tar.gz .
cp packaging/rpm/spline.spec ~/rpmbuild/SPECS/
rpmbuild -ba ~/rpmbuild/SPECS/spline.spec
```

Or on Fedora COPR, point a package at `https://github.com/Spondle/Spline` using `packaging/rpm/spline.spec`.

### Debian / Ubuntu (`.deb` package)

On Debian 13+ or Ubuntu 24.10+ (requires Libadwaita ≥ 1.6):

```bash
sudo apt install debhelper dpkg-dev meson pkgconf appstream desktop-file-utils \
  libgtk-4-dev libadwaita-1-dev libcairo2-dev libpango1.0-dev libxml2-dev
dpkg-buildpackage -us -uc -b
sudo apt install ../spline_*.deb
```

## Testing

```bash
meson test -C build -v
```
