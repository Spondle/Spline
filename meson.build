project('spline', 'c',
  version: '0.1.0',
  default_options: [
    'c_std=c11',
    'warning_level=2',
  ],
)

gnome = import('gnome')

gtk4_dep = dependency('gtk4', version: '>= 4.12')
adw_dep = dependency('libadwaita-1', version: '>= 1.6')
cairo_dep = dependency('cairo')
pangocairo_dep = dependency('pangocairo')
xml_dep = dependency('libxml-2.0')
math_dep = meson.get_compiler('c').find_library('m', required: false)

resources = gnome.compile_resources('spline-resources',
  'data/spline.gresource.xml',
  source_dir: 'data',
)

core_sources = files(
  'src/spline-geometry.c',
  'src/spline-document.c',
  'src/spline-renderer.c',
  'src/spline-io.c',
)

app_sources = core_sources + files(
  'src/main.c',
  'src/spline-application.c',
  'src/spline-window.c',
  'src/spline-canvas.c',
  'src/spline-canvas-page.c',
  'src/spline-inspector.c',
  'src/spline-layers-panel.c',
  'src/spline-dialogs.c',
  'src/spline-preferences.c',
) + [resources]

executable('spline',
  app_sources,
  dependencies: [gtk4_dep, adw_dep, cairo_dep, pangocairo_dep, xml_dep, math_dep],
  include_directories: include_directories('src'),
  install: true,
)

install_data('data/io.github.spondle.Spline.desktop',
  install_dir: get_option('datadir') / 'applications',
)

install_data('data/io.github.spondle.Spline.metainfo.xml',
  install_dir: get_option('datadir') / 'metainfo',
)

install_data('data/icons/scalable/apps/io.github.spondle.Spline.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps',
)

install_data('data/icons/symbolic/apps/io.github.spondle.Spline-symbolic.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/symbolic/apps',
)

test_core = executable('test-core',
  core_sources + files('src/spline-preferences.c', 'tests/test-core.c'),
  dependencies: [gtk4_dep, adw_dep, cairo_dep, pangocairo_dep, xml_dep, math_dep],
  include_directories: include_directories('src'),
)

test('spline-core', test_core)
