project('appimage-manager', ['c', 'cpp'],
  version: files('VERSION'),
  meson_version: '>=1.1',
  default_options: [
    'cpp_std=c++23',
    'cpp_extensions=false',
    'warning_level=2',
    'b_ndebug=if-release',
  ],
)

# noctalia-ui static library, copied into the source tree by the Nix package.
# Enable the codec pack so installed AppImage icons (.png/.svg) can be decoded.
noctalia_ui_build_codecs = true
subdir('lib')

app_include = include_directories('src')

# xdg-decoration: lets the compositor draw the window frame when the user asks for it.
wayland_protocols_dep = dependency('wayland-protocols', version: '>=1.31')
wayland_scanner = find_program('wayland-scanner')
wayland_protocols_root = wayland_protocols_dep.get_variable('pkgdatadir')
xdg_decoration_xml = wayland_protocols_root / 'unstable/xdg-decoration/xdg-decoration-unstable-v1.xml'
xdg_decoration_header = custom_target(
  'xdg-decoration-client-header',
  input: xdg_decoration_xml,
  output: 'xdg-decoration-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)
xdg_decoration_code = custom_target(
  'xdg-decoration-private-code',
  input: xdg_decoration_xml,
  output: 'xdg-decoration-unstable-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

app_sources = files(
  'src/main.cpp',
  'src/app/app.cpp',
  'src/app/cli.cpp',
  'src/app/config.cpp',
  'src/app/details_page.cpp',
  'src/app/desktop_override.cpp',
  'src/app/install_page.cpp',
  'src/app/installer.cpp',
  'src/app/isolation.cpp',
  'src/app/launch_config.cpp',
  'src/app/manager_page.cpp',
  'src/app/settings_page.cpp',
  'src/app/log.cpp',
  'src/app/main_loop.cpp',
  'src/app/notify.cpp',
  'src/app/sandbox.cpp',
  'src/app/decoration.cpp',
  'src/app/dnd.cpp',
  'src/app/updater.cpp',
)
app_sources += [xdg_decoration_header, xdg_decoration_code]

app_assets = get_option('prefix') / get_option('datadir') / 'appimage-manager' / 'assets'

# How installed AppImages are started is a build-time choice, not a setting:
# the Nix package builds with appimage-run (NixOS), distro builds run the image
# directly.
appimage_runner_uses_wrapper = get_option('appimage_runner') == 'appimage-run'

app_deps = [noctalia_ui_dep, dependency('libcurl')]
if noctalia_ui_build_codecs
  app_deps += [noctalia_ui_codecs_dep]
endif

appimage_manager = executable('appimage-manager',
  app_sources,
  include_directories: [app_include],
  dependencies: app_deps,
  cpp_args: [
    '-DAIM_ASSETSDIR="@0@"'.format(app_assets),
    '-DAIM_VERSION="@0@"'.format(meson.project_version()),
    '-DAIM_USE_APPIMAGE_RUN=@0@'.format(appimage_runner_uses_wrapper ? '1' : '0'),
  ],
  install: true,
)

# Assets the noctalia-ui library loads at runtime (glyph font and metadata).
install_subdir('lib/assets', install_dir: get_option('datadir') / 'appimage-manager')
install_data('assets/translations/en.json', 'assets/translations/zh.json',
  install_dir: get_option('datadir') / 'appimage-manager' / 'assets' / 'translations')
install_data('share/appimage-manager.desktop', install_dir: get_option('datadir') / 'applications')
install_data('share/appimage-manager.svg', install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps')


# Pure-logic checks: config parsing, override files, isolation state. Runs as
# `meson test` and from the Nix checkPhase.
test_units = executable('test-units',
  files(
    'tests/test_units.cpp',
    'src/app/config.cpp',
    'src/app/desktop_override.cpp',
    'src/app/isolation.cpp',
    'src/app/launch_config.cpp',
  ),
  include_directories: [app_include],
  dependencies: [noctalia_ui_dep],
  cpp_args: ['-DAIM_USE_APPIMAGE_RUN=0'],
  install: false,
)
test('units', test_units)

summary('version', meson.project_version())
