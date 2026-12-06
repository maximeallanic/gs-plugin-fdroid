/* Repository management as GNOME Software's Repositories dialog drives it: add
 * (with a first refresh), remove, enable, disable, and the repository GsApps.
 * Repositories are served by a fetcher from file fixtures; the converter is the
 * real one; every file lives under FDROID_TEST_TMP. */
#include "gs-fdroid-repo-app.h"
#include "gs-fdroid-search.h"
#include "gs-fdroid-silo.h"
#include "repos-env.h"

#define JAPANESE "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e"
#define ARABIC "\xd9\x85\xd8\xb3\xd8\xaa\xd9\x88\xd8\xaf\xd8\xb9"

static void
test_add_repo_from_link_refreshes (void)
{
  Fixture f;
  g_autofree char *link = g_strconcat (FIXTURE_LINK_PREFIX, fixture_fpr, NULL);
  g_autoptr(GError) error = NULL;
  g_autoptr(FdroidRepo) repo = fdroid_repo_from_link (link, &error);
  g_autofree char *text = NULL;
  g_autoptr(GPtrArray) reloaded = NULL;

  g_assert_no_error (error);
  fixture_init (&f);
  g_assert_false (g_file_test (f.conf, G_FILE_TEST_EXISTS));
  g_assert_true (gs_fdroid_repos_add (&f.store, repo, NULL, &error));
  g_assert_no_error (error);

  /* the entry was fetched and verified, and the catalogue converted */
  g_assert_cmpuint (requests->len, >=, 2);
  g_assert_cmpstr (g_ptr_array_index (requests, 0), ==, FIXTURE_URL "/entry.jar");
  g_assert_true (cache_has (&f, FIXTURE_URL, "catalogue.xml.gz"));
  /* only now is it in repos.conf, and in memory */
  text = conf_text (&f);
  g_assert_nonnull (text);
  g_assert_nonnull (strstr (text, FIXTURE_URL));
  g_assert_cmpuint (f.store.repos->len, ==, 2);
  reloaded = fdroid_repos_load (f.conf, &error);
  g_assert_no_error (error);
  g_assert_cmpuint (reloaded->len, ==, 2);
  g_assert_cmpstr (((FdroidRepo *) g_ptr_array_index (reloaded, 1))->name, ==, "fixture.test");
  g_assert_true (((FdroidRepo *) g_ptr_array_index (reloaded, 1))->enabled);
  fixture_clear (&f);
}

static void
test_remove_default_refused (void)
{
  Fixture f;
  g_autoptr(GError) error = NULL;

  fixture_init (&f);
  g_assert_false (gs_fdroid_repos_remove (&f.store, FDROID_DEFAULT_REPO_URL, &error));
  g_assert_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_NOT_SUPPORTED);
  g_clear_error (&error);
  g_assert_cmpuint (f.store.repos->len, ==, 1);
  g_assert_false (g_file_test (f.conf, G_FILE_TEST_EXISTS));
  /* it can be disabled, and enabled again */
  g_assert_true (gs_fdroid_repos_set_enabled (&f.store, FDROID_DEFAULT_REPO_URL, FALSE, &error));
  g_assert_no_error (error);
  g_assert_false (((FdroidRepo *) g_ptr_array_index (f.store.repos, 0))->enabled);
  g_assert_true (gs_fdroid_repos_set_enabled (&f.store, FDROID_DEFAULT_REPO_URL, TRUE, &error));
  g_assert_true (((FdroidRepo *) g_ptr_array_index (f.store.repos, 0))->enabled);
  fixture_clear (&f);
}

static guint
search_count (Fixture *f, GsPlugin *plugin, const char *keyword, const char *origin)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *blob = g_build_filename (f->dir, "components.xmlb", NULL);
  g_autoptr(XbSilo) silo = gs_fdroid_silo_build_for (f->store.repos, f->cache, blob, NULL, &error);
  g_autoptr(GsAppList) found = gs_app_list_new ();
  const char *keywords[] = { keyword, NULL };
  guint n = 0;

  g_assert_no_error (error);
  g_assert_nonnull (silo);
  g_assert_true (gs_fdroid_search (plugin, silo, keywords, found, NULL, &error));
  g_assert_no_error (error);
  for (guint i = 0; i < gs_app_list_length (found); i++)
    if (origin == NULL || g_strcmp0 (gs_app_get_origin (gs_app_list_index (found, i)), origin) == 0)
      n++;
  return n;
}

static void
test_disable_hides_apps (void)
{
  Fixture f;
  g_autoptr(GsPlugin) plugin = make_test_plugin ();
  g_autoptr(FdroidRepo) repo = fixture_repo ("Fixture", FIXTURE_URL);
  g_autoptr(GError) error = NULL;

  fixture_init (&f);
  g_assert_true (gs_fdroid_repos_add (&f.store, repo, NULL, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (search_count (&f, plugin, "Manager", NULL), ==, 1);

  g_assert_true (gs_fdroid_repos_set_enabled (&f.store, FIXTURE_URL, FALSE, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (search_count (&f, plugin, "Manager", NULL), ==, 0);
  /* disabled is remembered across a reload, and its cache is kept */
  {
    g_autoptr(GPtrArray) again = fdroid_repos_load (f.conf, &error);

    g_assert_no_error (error);
    g_assert_false (((FdroidRepo *) g_ptr_array_index (again, 1))->enabled);
  }
  g_assert_true (cache_has (&f, FIXTURE_URL, "catalogue.xml.gz"));

  g_assert_true (gs_fdroid_repos_set_enabled (&f.store, FIXTURE_URL, TRUE, &error));
  g_assert_cmpuint (search_count (&f, plugin, "Manager", NULL), ==, 1);
  fixture_clear (&f);
}

static void
test_duplicates_refused (void)
{
  Fixture f;
  g_autoptr(FdroidRepo) first = fixture_repo ("Fixture", FIXTURE_URL);
  g_autoptr(FdroidRepo) same_name = fixture_repo ("Fixture", "https://other.test/repo");
  g_autoptr(FdroidRepo) same_url = fixture_repo ("Another", "https://FIXTURE.test/repo/");
  g_autoptr(FdroidRepo) as_default = fixture_repo (FDROID_DEFAULT_REPO_NAME, "https://third.test/repo");
  g_autoptr(GError) error = NULL;
  g_autofree char *before = NULL;

  fixture_init (&f);
  g_assert_true (gs_fdroid_repos_add (&f.store, first, NULL, &error));
  g_assert_no_error (error);
  before = conf_text (&f);
  g_ptr_array_set_size (requests, 0);

  g_assert_false (gs_fdroid_repos_add (&f.store, same_name, NULL, &error));
  g_assert_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED);
  g_assert_nonnull (strstr (error->message, "Fixture"));
  g_clear_error (&error);
  g_assert_false (gs_fdroid_repos_add (&f.store, same_url, NULL, &error));
  g_assert_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED);
  g_clear_error (&error);
  g_assert_false (gs_fdroid_repos_add (&f.store, as_default, NULL, &error));
  g_assert_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED);
  g_clear_error (&error);
  /* refused before any network access, and nothing changed */
  g_assert_cmpuint (requests->len, ==, 0);
  g_assert_cmpuint (f.store.repos->len, ==, 2);
  {
    g_autofree char *after = conf_text (&f);

    g_assert_cmpstr (before, ==, after);
  }
  fixture_clear (&f);
}

static void
test_failed_first_refresh_changes_nothing (void)
{
  Fixture f;
  g_autoptr(FdroidRepo) good = fixture_repo ("Good", FIXTURE_URL);
  g_autoptr(FdroidRepo) wrong = fdroid_repo_new ("Wrong", "https://wrong.test/repo", OTHER_SHA256, NULL);
  g_autoptr(FdroidRepo) missing = fixture_repo ("Missing", "https://missing.test/nothing-here");
  g_autoptr(GError) error = NULL;
  g_autofree char *before = NULL;

  fixture_init (&f);
  /* a failed first add with no repos.conf yet creates none */
  g_assert_false (gs_fdroid_repos_add (&f.store, wrong, NULL, &error));
  g_assert_nonnull (error);
  g_assert_false (g_error_matches (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_NOT_SUPPORTED));
  g_clear_error (&error);
  g_assert_false (g_file_test (f.conf, G_FILE_TEST_EXISTS));
  g_assert_false (cache_has (&f, "https://wrong.test/repo", "entry.timestamp"));
  {
    g_autofree char *dir = fdroid_repo_cache_path (f.cache, "https://wrong.test/repo");

    g_assert_false (g_file_test (dir, G_FILE_TEST_EXISTS));
  }

  g_assert_true (gs_fdroid_repos_add (&f.store, good, NULL, &error));
  before = conf_text (&f);
  /* an unreachable repository (here: no entry.jar at all) is refused as well,
   * with the reason, and the v2 requirement */
  g_assert_false (gs_fdroid_repos_add (&f.store, missing, NULL, &error));
  g_assert_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED);
  g_assert_nonnull (strstr (error->message, "Missing"));
  g_assert_nonnull (strstr (error->message, "entry.jar"));
  g_clear_error (&error);
  g_assert_cmpuint (f.store.repos->len, ==, 2);
  {
    g_autofree char *after = conf_text (&f);
    g_autofree char *dir = fdroid_repo_cache_path (f.cache, "https://missing.test/nothing-here");

    g_assert_cmpstr (before, ==, after);
    g_assert_false (g_file_test (dir, G_FILE_TEST_EXISTS));
  }
  fixture_clear (&f);
}

static void
test_remove_deletes_cache_only_of_that_repo (void)
{
  Fixture f;
  g_autoptr(FdroidRepo) a = fixture_repo ("A", FIXTURE_URL);
  g_autoptr(FdroidRepo) b = fixture_repo ("B", "https://second.test/repo");
  g_autoptr(GError) error = NULL;

  fixture_init (&f);
  g_assert_true (gs_fdroid_repos_add (&f.store, a, NULL, &error));
  g_assert_true (gs_fdroid_repos_add (&f.store, b, NULL, &error));
  g_assert_no_error (error);
  g_assert_true (gs_fdroid_repos_remove (&f.store, FIXTURE_URL, &error));
  g_assert_no_error (error);
  {
    g_autofree char *dir = fdroid_repo_cache_path (f.cache, FIXTURE_URL);

    g_assert_false (g_file_test (dir, G_FILE_TEST_EXISTS));
  }
  g_assert_true (cache_has (&f, "https://second.test/repo", "catalogue.xml.gz"));
  g_assert_cmpuint (f.store.repos->len, ==, 2);
  g_assert_cmpstr (((FdroidRepo *) g_ptr_array_index (f.store.repos, 1))->name, ==, "B");
  {
    g_autofree char *text = conf_text (&f);

    g_assert_null (strstr (text, "fixture.test"));
  }
  /* an unknown repository is an error, not a silent success */
  g_assert_false (gs_fdroid_repos_remove (&f.store, FIXTURE_URL, &error));
  g_assert_nonnull (error);
  fixture_clear (&f);
}

/* The list changes even when only the cache of the removed repository cannot be
 * deleted: the error is reported, and "changed" tells the plugin to invalidate the
 * silo and notify GNOME Software (it does so whenever store.changed is set). */
static void
test_remove_cache_failure_still_changes_list (void)
{
  Fixture f;
  g_autoptr(FdroidRepo) a = fixture_repo ("A", FIXTURE_URL);
  g_autoptr(GError) error = NULL;
  g_autofree char *dir = NULL;
  g_autofree char *text = NULL;

  fixture_init (&f);
  g_assert_true (gs_fdroid_repos_add (&f.store, a, NULL, &error));
  g_assert_no_error (error);
  g_assert_true (f.store.changed);
  dir = fdroid_repo_cache_path (f.cache, FIXTURE_URL);
  {
    g_autofree char *sub = g_build_filename (dir, "unexpected-subdir", NULL);

    g_assert_cmpint (g_mkdir (sub, 0700), ==, 0);
  }
  g_assert_false (gs_fdroid_repos_remove (&f.store, FIXTURE_URL, &error));
  g_assert_error (error, GS_PLUGIN_ERROR, GS_PLUGIN_ERROR_FAILED);
  g_assert_nonnull (strstr (error->message, "removed"));
  g_assert_true (f.store.changed);
  g_assert_cmpuint (f.store.repos->len, ==, 1);
  text = conf_text (&f);
  g_assert_null (strstr (text, "fixture.test"));
  /* a refused operation changes nothing */
  g_clear_error (&error);
  g_assert_false (gs_fdroid_repos_remove (&f.store, FDROID_DEFAULT_REPO_URL, &error));
  g_assert_false (f.store.changed);
  fixture_clear (&f);
}

/* The converter gets "--repo-name=<name>" as ONE argument: a name that looks
 * like an option cannot be taken for one. */
static void
test_repo_name_is_one_argument (void)
{
  Fixture f;
  g_autofree char *wrapper = NULL;
  g_autofree char *argv_log = NULL;
  g_autofree char *script = NULL;
  g_autoptr(FdroidRepo) repo = fixture_repo ("--out-xml", FIXTURE_URL);
  g_autoptr(GError) error = NULL;
  g_autofree char *logged = NULL;
  g_auto(GStrv) lines = NULL;
  gboolean found = FALSE;

  fixture_init (&f);
  wrapper = g_build_filename (f.dir, "convert-wrapper.sh", NULL);
  argv_log = g_build_filename (f.dir, "argv.log", NULL);
  script = g_strdup_printf ("#!/bin/sh\nfor a in \"$@\"; do printf '%%s\\n' \"$a\" >> '%s'; done\nexec '%s' \"$@\"\n",
                            argv_log, real_converter);
  g_assert_true (g_file_set_contents (wrapper, script, -1, &error));
  g_assert_cmpint (g_chmod (wrapper, 0700), ==, 0);
  g_setenv ("GS_FDROID_CONVERT", wrapper, TRUE);
  g_assert_true (gs_fdroid_repos_add (&f.store, repo, NULL, &error));
  g_setenv ("GS_FDROID_CONVERT", real_converter, TRUE);
  g_assert_no_error (error);
  g_assert_true (g_file_get_contents (argv_log, &logged, NULL, &error));
  lines = g_strsplit (logged, "\n", -1);
  for (guint i = 0; lines[i] != NULL; i++)
    {
      g_assert_cmpstr (lines[i], !=, "--repo-name");
      if (g_str_equal (lines[i], "--repo-name=--out-xml"))
        found = TRUE;
    }
  g_assert_true (found);
  g_assert_cmpuint (search_count (&f, make_test_plugin (), "Manager", "--out-xml"), ==, 1);
  g_assert_cmpint (g_unlink (wrapper), ==, 0);
  g_assert_cmpint (g_unlink (argv_log), ==, 0);
  fixture_clear (&f);
}

/* A repository may be named in any script; its apps carry that origin. */
static void
test_non_latin_names_work_end_to_end (void)
{
  const char *names[] = { JAPANESE, ARABIC, NULL };

  for (guint i = 0; names[i] != NULL; i++)
    {
      Fixture f;
      g_autoptr(FdroidRepo) repo = fixture_repo (names[i], FIXTURE_URL);
      g_autoptr(GError) error = NULL;
      g_autoptr(GPtrArray) again = NULL;
      g_autoptr(GsApp) app = NULL;
      g_autoptr(GsPlugin) plugin = make_test_plugin ();

      fixture_init (&f);
      g_assert_true (gs_fdroid_repos_add (&f.store, repo, NULL, &error));
      g_assert_no_error (error);
      g_assert_cmpuint (search_count (&f, plugin, "Manager", names[i]), ==, 1);
      again = fdroid_repos_load (f.conf, &error);
      g_assert_no_error (error);
      g_assert_cmpstr (((FdroidRepo *) g_ptr_array_index (again, 1))->name, ==, names[i]);
      app = gs_fdroid_repo_app_new (plugin, g_ptr_array_index (again, 1), GS_APP_STATE_INSTALLED);
      g_assert_cmpstr (gs_app_get_name (app), ==, names[i]);
      fixture_clear (&f);
    }
}

int
main (int argc, char **argv)
{
  int rc;

  g_test_init (&argc, &argv, NULL);
  repos_env_init ();
  g_test_add_func ("/repos-plugin/add_repo_from_link_refreshes", test_add_repo_from_link_refreshes);
  g_test_add_func ("/repos-plugin/remove_default_refused", test_remove_default_refused);
  g_test_add_func ("/repos-plugin/disable_hides_apps", test_disable_hides_apps);
  g_test_add_func ("/repos-plugin/duplicates_refused", test_duplicates_refused);
  g_test_add_func ("/repos-plugin/failed_first_refresh_changes_nothing", test_failed_first_refresh_changes_nothing);
  g_test_add_func ("/repos-plugin/remove_deletes_its_cache_only", test_remove_deletes_cache_only_of_that_repo);
  g_test_add_func ("/repos-plugin/remove_cache_failure_still_changes_list", test_remove_cache_failure_still_changes_list);
  g_test_add_func ("/repos-plugin/repo_name_is_one_argument", test_repo_name_is_one_argument);
  g_test_add_func ("/repos-plugin/non_latin_names_end_to_end", test_non_latin_names_work_end_to_end);
  rc = g_test_run ();
  repos_env_clear ();
  return rc;
}
