test_data_dir = meson.current_source_dir() / 'data'
test_tmp_dir = meson.current_build_dir() / 'scratch'

fdroid_tests = {
  'test-repos' : files('test-repos.c'),
  'test-entry' : files('test-entry.c'),
  'test-apk' : files('test-apk.c'),
  'test-actions' : files('test-actions.c'),
  'test-actions-extra' : files('test-actions-extra.c'),
  'test-suggested' : files('test-suggested.c'),
}

convert_test = executable('test-convert', 'test-convert.c', dependencies : fdroid_convert_dep)
test('test-convert', convert_test, depends : gs_fdroid_convert,
  env : {'FDROID_TEST_DATA' : test_data_dir, 'FDROID_TEST_TMP' : test_tmp_dir,
         'FDROID_CONVERT' : gs_fdroid_convert.full_path()})

convert_izzy_test = executable('test-convert-izzy', 'test-convert-izzy.c', dependencies : fdroid_convert_dep)
test('test-convert-izzy', convert_izzy_test, depends : gs_fdroid_convert,
  env : {'FDROID_TEST_DATA' : test_data_dir, 'FDROID_TEST_TMP' : test_tmp_dir,
         'FDROID_CONVERT' : gs_fdroid_convert.full_path()})

convert_af_test = executable('test-convert-antifeatures', 'test-convert-antifeatures.c', dependencies : fdroid_convert_dep)
test('test-convert-antifeatures', convert_af_test, depends : gs_fdroid_convert,
  env : {'FDROID_TEST_DATA' : test_data_dir, 'FDROID_TEST_TMP' : test_tmp_dir,
         'FDROID_CONVERT' : gs_fdroid_convert.full_path()})

refresh_test = executable('test-refresh', 'test-refresh.c', dependencies : fdroid_core_dep)
test('test-refresh', refresh_test, depends : gs_fdroid_convert,
  env : {'FDROID_TEST_DATA' : test_data_dir, 'FDROID_TEST_TMP' : test_tmp_dir,
         'GS_FDROID_CONVERT' : gs_fdroid_convert.full_path()})

module_test = executable('test-plugin-module', 'test-plugin-module.c',
  c_args : ['-DI_KNOW_THE_GNOME_SOFTWARE_API_IS_SUBJECT_TO_CHANGE'],
  dependencies : [glib_dep, gobject_dep, gmodule_dep, gnome_software_dep])
test('test-plugin-module', module_test, depends : gs_plugin_fdroid,
  env : {'FDROID_PLUGIN_MODULE' : gs_plugin_fdroid.full_path()})

# The catalogue-facing code of the plugin, built without the plugin module.
gs_glue_sources = files(
  '../src/gs-fdroid-adopt.c',
  '../src/gs-fdroid-antifeatures.c',
  '../src/gs-fdroid-create.c',
  '../src/gs-fdroid-download.c',
  '../src/gs-fdroid-search.c',
  '../src/gs-fdroid-installed.c',
  '../src/gs-fdroid-listing.c',
  '../src/gs-fdroid-refine.c',
)
# Repository management and the repository GsApps; the silo builder is shared with the plugin.
gs_repos_sources = files(
  '../src/gs-fdroid-fetch.c',
  '../src/gs-fdroid-repo-app.c',
  '../src/gs-fdroid-repos-manage.c',
  '../src/gs-fdroid-silo.c',
)
gs_glue_args = ['-DI_KNOW_THE_GNOME_SOFTWARE_API_IS_SUBJECT_TO_CHANGE', '-Wno-unused-parameter']
gs_glue_deps = [fdroid_core_dep, dependency('libsoup-3.0'), dependency('xmlb'), dependency('appstream'), gnome_software_dep]

refine_test = executable('test-refine', ['test-refine.c', gs_glue_sources],
  c_args : gs_glue_args, dependencies : gs_glue_deps)
test('test-refine', refine_test, depends : gs_fdroid_convert,
  env : {'FDROID_TEST_DATA' : test_data_dir, 'FDROID_TEST_TMP' : test_tmp_dir,
         'GS_FDROID_CONVERT' : gs_fdroid_convert.full_path()})

adopt_test = executable('test-adopt', ['test-adopt.c', gs_glue_sources],
  c_args : gs_glue_args, dependencies : gs_glue_deps)
test('test-adopt', adopt_test,
  env : {'FDROID_TEST_DATA' : test_data_dir, 'FDROID_TEST_TMP' : test_tmp_dir})

repos_plugin_test = executable('test-repos-plugin',
  ['test-repos-plugin.c', gs_glue_sources, gs_repos_sources],
  c_args : gs_glue_args + ['-DPACKAGE_VERSION="@0@"'.format(meson.project_version())], dependencies : gs_glue_deps)
test('test-repos-plugin', repos_plugin_test, depends : gs_fdroid_convert,
  env : {'FDROID_TEST_DATA' : test_data_dir, 'FDROID_TEST_TMP' : test_tmp_dir,
         'GS_FDROID_CONVERT' : gs_fdroid_convert.full_path()})

foreach name : ['test-repos-app']
  exe = executable(name, [name + '.c', gs_glue_sources, gs_repos_sources],
    c_args : gs_glue_args + ['-DPACKAGE_VERSION="@0@"'.format(meson.project_version())], dependencies : gs_glue_deps)
  test(name, exe, env : {'FDROID_TEST_DATA' : test_data_dir, 'FDROID_TEST_TMP' : test_tmp_dir,
                         'GS_FDROID_CONVERT' : gs_fdroid_convert.full_path()}, depends : gs_fdroid_convert)
endforeach

foreach name : ['test-state', 'test-state-robust', 'test-apps', 'test-antifeatures', 'test-download']
  exe = executable(name, [name + '.c', gs_glue_sources],
    c_args : gs_glue_args, dependencies : gs_glue_deps)
  test(name, exe, env : {'FDROID_TEST_DATA' : test_data_dir, 'FDROID_TEST_TMP' : test_tmp_dir})
endforeach

foreach name, sources : fdroid_tests
  exe = executable(name, sources, dependencies : fdroid_core_dep)
  test(name, exe, env : {'FDROID_TEST_DATA' : test_data_dir, 'FDROID_TEST_TMP' : test_tmp_dir})
endforeach
