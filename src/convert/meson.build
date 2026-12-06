fdroid_convert_sources = files(
  'fdroid-categories.c',
  'fdroid-component.c',
  'fdroid-description.c',
  'fdroid-index.c',
  'fdroid-xml.c',
)

fdroid_convert_lib = static_library('fdroid-convert-core',
  fdroid_convert_sources,
  dependencies : fdroid_core_dep)

fdroid_convert_dep = declare_dependency(
  link_with : fdroid_convert_lib,
  include_directories : include_directories('.'),
  dependencies : fdroid_core_dep)

gs_fdroid_convert = executable('gs-fdroid-convert',
  'main.c',
  dependencies : fdroid_convert_dep,
  install : true,
  install_dir : get_option('libexecdir') / 'gnome-software-fdroid')
