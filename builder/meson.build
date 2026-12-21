# Optional host-side ROM builder. QImage validates custom icons.
qt6 = import('qt6')
builder_qt = dependency('qt6', modules: ['Core', 'Gui', 'Concurrent'], native: true)
builder_widgets_qt = dependency('qt6', modules: ['Core', 'Gui', 'Widgets', 'Concurrent'], native: true)
builder_test_qt = dependency('qt6', modules: ['Test'], native: true)
builder_includes = include_directories('.')

builder_backend = static_library(
  'p8vc-builder-backend',
  'BuildProfile.cpp',
  'ProfileStore.cpp',
  'InputValidator.cpp',
  'ArtifactExporter.cpp',
  'MesonDriver.cpp',
  'BuildController.cpp',
  'EnvironmentProbe.cpp',
  qt6.preprocess(moc_headers: 'BuildController.hpp', dependencies: builder_qt),
  dependencies: builder_qt,
  native: true,
  override_options: ['cpp_std=c++17'],
)

foreach suite : ['models', 'process']
  source = 'tests/test_' + suite + '.cpp'
  runner = executable(
    'p8vc-builder-' + suite + '-test',
    source,
    qt6.preprocess(moc_sources: source, include_directories: builder_includes,
                   dependencies: [builder_qt, builder_test_qt]),
    include_directories: builder_includes,
    link_with: builder_backend,
    dependencies: [builder_qt, builder_test_qt],
    cpp_args: ['-DP8VC_REPO_ROOT="' + meson.project_source_root() + '"'],
    native: true,
    build_by_default: false,
    override_options: ['cpp_std=c++17'],
  )
  test('builder-' + suite, runner, timeout: 120)
endforeach

builder_app = executable(
  'p8vc-builder',
  files('main.cpp', 'MainWindow.cpp'),
  qt6.preprocess(moc_headers: 'MainWindow.hpp', include_directories: builder_includes,
                 dependencies: builder_widgets_qt),
  include_directories: builder_includes,
  link_with: builder_backend,
  dependencies: builder_widgets_qt,
  cpp_args: ['-DP8VC_REPO_ROOT="' + meson.project_source_root() + '"'],
  native: true,
  override_options: ['cpp_std=c++17']
)

test('builder-standalone', builder_app,
  args: [
    '--cart', 'carts/stdlib.p8',
    '--build-dir', meson.current_build_dir() / 'standalone-ui',
    '--format', 'cia',
    '--vc-banner',
    '--overwrite',
    '--build',
  ],
  timeout: 120,
)

ui_source = 'tests/test_ui.cpp'
builder_ui_test = executable(
  'p8vc-builder-ui-test',
  files(ui_source, 'MainWindow.cpp'),
  qt6.preprocess(moc_headers: ['MainWindow.hpp', 'tests/TestUi.hpp'],
                 include_directories: builder_includes,
                 dependencies: [builder_widgets_qt, builder_test_qt]),
  include_directories: builder_includes,
  link_with: builder_backend,
  dependencies: [builder_widgets_qt, builder_test_qt],
  cpp_args: ['-DP8VC_REPO_ROOT="' + meson.project_source_root() + '"'],
  native: true,
  build_by_default: false,
  override_options: ['cpp_std=c++17'],
)
test('builder-ui', builder_ui_test, timeout: 120)
