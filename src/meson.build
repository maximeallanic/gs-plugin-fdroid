# Modules shared by the plugin and the helper CLI. Later tasks append sources here.
fdroid_core_sources = files(
  'fdroid-apk.c',
  'fdroid-error.c',
  'fdroid-repos.c',
  'fdroid-repo-check.c',
  'fdroid-entry.c',
  'fdroid-refresh.c',
  'fdroid-state.c',
  'fdroid-update.c',
  'fdroid-antifeatures.c',
  'fdroid-atl.c',
  'fdroid-install.c',
  'fdroid-suggested.c',
)

fdroid_core_deps = [glib_dep, gio_dep, dependency('gio-unix-2.0'), json_dep, gnutls_dep, archive_dep]

fdroid_core = static_library('fdroid-core',
  fdroid_core_sources,
  dependencies : fdroid_core_deps)

fdroid_core_dep = declare_dependency(
  link_with : fdroid_core,
  include_directories : include_directories('.'),
  dependencies : fdroid_core_deps)
subdir('convert')

gnome_software_dep = dependency('gnome-software', version : '>= 51')

# GNOME Software loads plugins named libgs_plugin_<name>.so from its plugin directory,
# which gnome-software.pc publishes; the install directory is read from there.
gs_plugin_fdroid = shared_module('gs_plugin_fdroid',
  sources : files(
    'gs-fdroid-adopt.c',
    'gs-fdroid-antifeatures.c',
    'gs-fdroid-create.c',
    'gs-fdroid-download.c',
    'gs-fdroid-fetch.c',
    'gs-fdroid-installed.c',
    'gs-fdroid-listing.c',
    'gs-fdroid-refine.c',
    'gs-fdroid-repo-app.c',
    'gs-fdroid-repos-manage.c',
    'gs-fdroid-search.c',
    'gs-fdroid-silo.c',
    'gs-plugin-fdroid.c',
    'gs-plugin-fdroid-actions.c',
    'gs-plugin-fdroid-query.c',
    'gs-plugin-fdroid-refresh.c',
    'gs-plugin-fdroid-repos.c',
  ),
  c_args : ['-DI_KNOW_THE_GNOME_SOFTWARE_API_IS_SUBJECT_TO_CHANGE', '-Wno-unused-parameter', '-DG_LOG_DOMAIN="GsPluginFdroid"', '-DPACKAGE_VERSION="@0@"'.format(meson.project_version())],
  dependencies : [fdroid_core_dep, dependency('libsoup-3.0'), gnome_software_dep],
  install : true,
  install_dir : gnome_software_dep.get_variable(pkgconfig : 'plugindir'))
