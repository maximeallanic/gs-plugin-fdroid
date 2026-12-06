project('gs-plugin-fdroid', 'c',
  version : '0.1.0',
  license : 'GPL-2.0-or-later',
  meson_version : '>= 1.0',
  default_options : ['c_std=gnu11', 'warning_level=2'])

glib_dep = dependency('glib-2.0', version : '>= 2.76')
gio_dep = dependency('gio-2.0')
json_dep = dependency('json-glib-1.0')
gnutls_dep = dependency('gnutls', version : '>= 3.6')
archive_dep = dependency('libarchive')
gmodule_dep = dependency('gmodule-2.0')
gobject_dep = dependency('gobject-2.0')

add_project_arguments('-DGETTEXT_PACKAGE="gs-plugin-fdroid"', language : 'c')

subdir('src')
subdir('tests')
