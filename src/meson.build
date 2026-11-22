homed_sources = files(
  'main.c',
  'rcl-home.c',
  'rcl-nss.c',
  'rcl-membership-dedup.c',
  'rcl-varlink.c',
  'rcl-varlink-limits.c',
  'rcl-varlink-worker.c',
  'rcl-varlink-server.c',
)

executable('homed', homed_sources,
  dependencies: [glib_dep, gio_dep, gio_unix, json_glib, polkit],
  include_directories: [config_h_inc, include_directories('.')],
  install: true,
  install_dir: get_option('libexecdir'),
  gnu_symbol_visibility: 'hidden',
  c_args: ['-DGLIB_DISABLE_DEPRECATION_WARNINGS'])

if get_option('homectl')
  homectl = executable('homectl', 'homectl.c',
    dependencies: [glib_dep, gio_dep, json_glib],
    include_directories: config_h_inc,
    install: true)
endif
